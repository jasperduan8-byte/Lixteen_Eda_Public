#include <lixteen/util/length_text.h>
#include "kicad_wb/lixteen_calculator_dialog.h"
#include "kicad_wb/lixteen_calculator_modes.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/str.h"
#include "lixteen/pcb/stackup_impedance.h"
#include "lixteen/sim/sim_types.h"
#include <lixteen_theme_bridge.h>

#include <limits>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace lixteen::wb
{
namespace
{

constexpr double kPi = 3.14159265358979323846;

using lixteen::util::ToLowerAscii;
using lixteen::wb::Wx;
inline std::string Utf8(const wxString& s) { return lixteen::wb::SafeUtf8(s); }

std::string FmtNum(double v, int prec = 2)
{
    if (!std::isfinite(v)) return "--";
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << v;
    std::string s = oss.str();
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

std::string FieldNumber(double value)
{
    if (value == 0.0 || std::abs(value) >= 0.01)
        return FmtNum(value, 4);
    if (std::abs(value) >= 1e-9)
        return FmtNum(value, 10);

    std::ostringstream out;
    out << std::setprecision(6) << value;
    return out.str();
}

std::string LengthFieldText(double mm, double display, bool mil)
{
    return std::abs(display) < 0.001 ? lixteen::units::LengthText(mm, mil) : FmtNum(display, 3);
}

std::string FmtOhm(double r)
{
    if (!std::isfinite(r) || r <= 0.0) return "--";
    if (r >= 1e6) return FmtNum(r * 1e-6, 3) + " MΩ";
    if (r >= 1e3) return FmtNum(r * 1e-3, 3) + " kΩ";
    if (r >= 1.0) return FmtNum(r, 2) + " Ω";
    return FmtNum(r * 1e3, 2) + " mΩ";
}

std::string FmtFarad(double c)
{
    if (!std::isfinite(c) || c <= 0.0) return "--";
    if (c >= 1e-3) return FmtNum(c * 1e3, 2) + " mF";
    if (c >= 1e-6) return FmtNum(c * 1e6, 2) + " μF";
    if (c >= 1e-9) return FmtNum(c * 1e9, 2) + " nF";
    return FmtNum(c * 1e12, 2) + " pF";
}

std::string FmtHenry(double l)
{
    if (!std::isfinite(l) || l <= 0.0) return "--";
    if (l >= 1.0)  return FmtNum(l, 3) + " H";
    if (l >= 1e-3) return FmtNum(l * 1e3, 2) + " mH";
    if (l >= 1e-6) return FmtNum(l * 1e6, 2) + " μH";
    return FmtNum(l * 1e9, 2) + " nH";
}

std::string FmtFreq(double f)
{
    if (!std::isfinite(f) || f <= 0.0) return "--";
    if (f >= 1e9) return FmtNum(f * 1e-9, 3) + " GHz";
    if (f >= 1e6) return FmtNum(f * 1e-6, 3) + " MHz";
    if (f >= 1e3) return FmtNum(f * 1e-3, 3) + " kHz";
    return FmtNum(f, 2) + " Hz";
}

std::string FmtTime(double t)
{
    if (!std::isfinite(t) || t <= 0.0) return "--";
    if (t >= 1.0)  return FmtNum(t, 3) + " s";
    if (t >= 1e-3) return FmtNum(t * 1e3, 3) + " ms";
    if (t >= 1e-6) return FmtNum(t * 1e6, 3) + " μs";
    if (t >= 1e-9) return FmtNum(t * 1e9, 2) + " ns";
    return FmtNum(t * 1e12, 2) + " ps";
}

struct ToolCatalogItem
{
    std::string     id;
    std::string     category;
    std::string     name;
    std::string     subtitle;
    std::string     keywords;
    MacSemanticTint tint;
};

const std::vector<ToolCatalogItem>& ToolCatalog()
{
    static const std::vector<ToolCatalogItem> kItems = {
        // 1. 基础电路与无源网络
        {"rc_delay", "基础与无源网络", "RC 充电与延迟时间",
         "阶跃充放电时间常数 τ=RC、阈值触发延迟、10%-90% 上升时间与正反推 R/C",
         "rc delay 延迟 充电 复位 reset 时间常数", MacSemanticTint::Blue},
        {"crystal_load_cap", "基础与无源网络", "晶体负载/旁路电容",
         "石英晶振等效负载电容 CL 与外部起振匹配电容 C1/C2 双向匹配核算",
         "crystal 晶振 晶体 旁路 负载电容 cl c1 c2 osc", MacSemanticTint::Teal},
        {"resistor_divider", "基础与无源网络", "电阻分压与戴维南",
         "分压输出电压、带载修正、戴维南内阻、功耗核算与最佳 E96 1% 阻值配对",
         "divider 分压 电阻 采样 adc r1 r2 e96", MacSemanticTint::Blue},
        {"parallel_resistor", "基础与无源网络", "等效并联电阻",
         "2~4 支路并联等效电阻、总电流功耗及由目标阻值反推补并电阻 R2",
         "parallel 并联 电阻 req 补并", MacSemanticTint::Blue},
        {"parallel_capacitor", "基础与无源网络", "并联 / 串联电容",
         "多颗电容并联累加与串联降容计算，支持正推及反推补容/降容 C2",
         "capacitor 电容 并联 串联 c1 c2", MacSemanticTint::Teal},
        {"led_i2c_resistor", "基础与无源网络", "LED 限流 / I2C 上拉",
         "LED 限流电阻与功耗正反算，以及 I2C 开漏总线上拉阻值安全区间 Rmin~Rmax",
         "led 限流 i2c 上拉 pullup sda scl", MacSemanticTint::Amber},

        // 2. 滤波器与谐振网络
        {"lc_resonance", "滤波与谐振网络", "LC 谐振频率",
         "LC 谐振频率 f0 = 1/(2π√LC)、特性阻抗 Z0、品质因数 Q 与反推 L/C",
         "lc 谐振 resonance 频率 tank f0", MacSemanticTint::Violet},
        {"rc_rl_filter", "滤波与谐振网络", "低通 / 高通滤波器",
         "一阶 RC / RL 低通与高通滤波器截止频率 fc、幅频波特图与正反推 R/C/L",
         "filter 低通 高通 lpf hpf 滤波 波特图 截止频率", MacSemanticTint::Violet},
        {"pi_bandpass_filter", "滤波与谐振网络", "Π 型 (派型) 带通滤波",
         "三阶 Butterworth/Chebyshev Π 型带通 6 元件综合，以及精确 ABCD 矩阵 S21 频响分析",
         "pi 派型 带通 bandpass bpf 滤波器 s21 abcd", MacSemanticTint::Violet},

        // 3. 电源与 DC-DC 调节
        {"dcdc_fb_divider", "电源与 DC-DC 调节", "DC-DC 输出与 FB 调节",
         "根据芯片 FB 基准电压正反算 Rtop/Rbot、最佳 E96 配对、前馈 Cff 与 DAC 拉偏调压",
         "dcdc fb 反馈 稳压 buck boost ldo vout rtop rbot", MacSemanticTint::Amber},
        {"dcdc_inductor_ripple", "电源与 DC-DC 调节", "Buck / Boost 电感纹波",
         "同步降压/升压电感值、纹波电流 ΔIL、峰值/饱和电流 Isat 与最小输出电容核算",
         "buck boost 电感 纹波 ripple ccm dcm 电源", MacSemanticTint::Amber},

        // 4. PCB 阻抗与载流
        {"pcb_impedance", "PCB 阻抗与载流", "PCB 传输线阻抗",
         "表层微带/内层带状/共面波导及耦合差分 50Ω/90Ω/100Ω 线宽正反算（直连叠构引擎）",
         "impedance 阻抗 微带 带状 差分 50 90 100 叠构", MacSemanticTint::Copper},
        {"pcb_trace_current", "PCB 阻抗与载流", "走线载流与温升",
         "基于 IPC-2221 标准的 PCB 外层/内层走线安全载流、最小线宽、铜阻与压降正反算",
         "trace current 载流 线宽 温升 ipc 铜厚 oz", MacSemanticTint::Copper},

        // 5. 工程单位换算
        {"unit_converter", "工程单位换算", "mm ⇄ mil / dBm / 波长",
         "PCB 长度与铜厚 (mm/mil/inch/μm/oz)、射频功率 (dBm/mW/Vrms) 及频率-波长实时互换",
         "unit 单位 换算 mil mm inch oz dbm mw 波长 lambda", MacSemanticTint::Green},
    };
    return kItems;
}

wxColour TintColour(MacSemanticTint t, const MacThemePalette& pal)
{
    switch (t)
    {
    case MacSemanticTint::Blue:   return pal.accentBlue;
    case MacSemanticTint::Teal:   return pal.accentTeal;
    case MacSemanticTint::Amber:  return pal.accentAmber;
    case MacSemanticTint::Green:  return pal.accentGreen;
    case MacSemanticTint::Red:    return pal.accentRed;
    case MacSemanticTint::Violet: return pal.accentViolet;
    case MacSemanticTint::Copper: return pal.accentCopper;
    default:                      return pal.accent;
    }
}

void DrawCenteredText(wxGraphicsContext* gc, const std::string& txt, double cx, double cy)
{
    double tw = 0, th = 0;
    const wxString ws = Wx(txt);
    gc->GetTextExtent(ws, &tw, &th);
    gc->DrawText(ws, cx - 0.5 * tw, cy - 0.5 * th);
}

void DrawRightText(wxGraphicsContext* gc, const std::string& txt, double rx, double cy)
{
    double tw = 0, th = 0;
    const wxString ws = Wx(txt);
    gc->GetTextExtent(ws, &tw, &th);
    gc->DrawText(ws, rx - tw, cy - 0.5 * th);
}

// Draws UTF-8 text wrapped cleanly within maxW; returns total height consumed.
double DrawWrappedText(wxGraphicsContext* gc, const std::string& txt,
                       double x, double y, double maxW, double lineH, int maxLines = 2)
{
    const wxString ws = Wx(txt);
    double tw = 0, th = 0;
    gc->GetTextExtent(ws, &tw, &th);
    if (tw <= maxW || maxW < 40.0)
    {
        gc->DrawText(ws, x, y);
        return lineH;
    }
    double curY = y;
    std::size_t pos = 0;
    int lineCount = 0;
    while (pos < ws.size() && lineCount < maxLines)
    {
        std::size_t bestLen = 1;
        for (std::size_t len = 1; pos + len <= ws.size(); ++len)
        {
            double w = 0, h = 0;
            gc->GetTextExtent(ws.Mid(pos, len), &w, &h);
            if (w <= maxW) bestLen = len;
            else break;
        }
        wxString seg = ws.Mid(pos, bestLen);
        if (lineCount == maxLines - 1 && pos + bestLen < ws.size() && seg.size() > 2)
        {
            seg = seg.Left(seg.size() - 1) + wxString::FromUTF8("…");
        }
        gc->DrawText(seg, x, curY);
        pos += bestLen;
        curY += lineH;
        ++lineCount;
    }
    return curY - y;
}

}  // namespace

// ============================================================================
// Left Categorized Navigation Panel (Custom Zero-Legacy Scrollable List)
// ============================================================================
class CalcNavPanel : public wxScrolledWindow
{
public:
    CalcNavPanel(wxWindow* aParent, std::function<void(int)> aOnSelect) :
        wxScrolledWindow(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER),
        m_onSelect(std::move(aOnSelect))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetScrollRate(0, FromDIP(18));
        rebuildVisibleRows();
        Bind(wxEVT_PAINT, &CalcNavPanel::onPaint, this);
        Bind(wxEVT_MOTION, &CalcNavPanel::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
            if (m_hoverRow >= 0) { m_hoverRow = -1; Refresh(false); }
        });
        Bind(wxEVT_LEFT_DOWN, &CalcNavPanel::onLeftDown, this);
    }

    void SetThemeMode(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        const MacThemePalette pal = GetMacPalette(aMode);
        SetBackgroundColour(pal.cardBg);
        Refresh(false);
    }

    void SetSelectedToolIndex(int aIdx)
    {
        m_selectedToolIdx = aIdx;
        Refresh(false);
    }

    void SetFilterQuery(const std::string& aQuery)
    {
        m_filterLow = ToLowerAscii(aQuery);
        rebuildVisibleRows();
        Refresh(false);
    }

private:
    struct NavRow
    {
        bool        isHeader = false;
        std::string text;
        int         toolIdx = -1;
        MacSemanticTint tint = MacSemanticTint::None;
        int         y = 0;
        int         h = 0;
    };

    void rebuildVisibleRows()
    {
        m_rows.clear();
        const auto& items = ToolCatalog();
        std::string lastCat;
        int y = FromDIP(4);
        const int hdrH  = FromDIP(22);
        const int itemH = FromDIP(27);

        for (int i = 0; i < static_cast<int>(items.size()); ++i)
        {
            const auto& it = items[static_cast<std::size_t>(i)];
            if (!m_filterLow.empty())
            {
                const std::string hay = ToLowerAscii(it.name + " " + it.category + " " + it.keywords + " " + it.id);
                if (hay.find(m_filterLow) == std::string::npos) continue;
            }
            if (it.category != lastCat)
            {
                if (!m_rows.empty()) y += FromDIP(4);
                m_rows.push_back({true, it.category, -1, it.tint, y, hdrH});
                y += hdrH;
                lastCat = it.category;
            }
            m_rows.push_back({false, it.name, i, it.tint, y, itemH});
            y += itemH + FromDIP(1);
        }
        SetVirtualSize(wxSize(FromDIP(210), y + FromDIP(12)));
    }

    int hitRow(const wxPoint& pt) const
    {
        const wxPoint virt = CalcUnscrolledPosition(pt);
        for (int i = 0; i < static_cast<int>(m_rows.size()); ++i)
        {
            const auto& r = m_rows[static_cast<std::size_t>(i)];
            if (!r.isHeader && virt.y >= r.y && virt.y < r.y + r.h)
                return i;
        }
        return -1;
    }

    void onMotion(wxMouseEvent& evt)
    {
        const int hr = hitRow(evt.GetPosition());
        if (hr != m_hoverRow)
        {
            m_hoverRow = hr;
            SetCursor(hr >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
            Refresh(false);
        }
    }

    void onLeftDown(wxMouseEvent& evt)
    {
        const int hr = hitRow(evt.GetPosition());
        if (hr >= 0)
        {
            const int tid = m_rows[static_cast<std::size_t>(hr)].toolIdx;
            if (tid >= 0)
            {
                m_selectedToolIdx = tid;
                Refresh(false);
                if (m_onSelect) m_onSelect(tid);
            }
        }
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        DoPrepareDC(dc);
        const MacThemePalette pal = GetMacPalette(m_mode);
        const wxSize csz = GetClientSize();
        const wxSize vsz = GetVirtualSize();
        const int W = std::max(csz.x, vsz.x);
        const int H = std::max(csz.y, vsz.y);

        dc.SetBrush(wxBrush(pal.cardBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, W, H);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;

        const double padX = FromDIP(8);
        const double pillW = std::max(120.0, static_cast<double>(csz.x) - 2.0 * padX);

        for (int i = 0; i < static_cast<int>(m_rows.size()); ++i)
        {
            const auto& r = m_rows[static_cast<std::size_t>(i)];
            if (r.isHeader)
            {
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textSecondary);
                gc->DrawText(Wx(r.text), padX + FromDIP(4), r.y + FromDIP(6));
            }
            else
            {
                const bool sel = (r.toolIdx == m_selectedToolIdx);
                const bool hov = (i == m_hoverRow);
                const wxColour accent = TintColour(r.tint, pal);
                if (sel)
                {
                    gc->SetBrush(wxBrush(pal.pillActiveBg));
                    gc->SetPen(wxPen(accent, 1.2));
                    gc->DrawRoundedRectangle(padX, r.y + 1.0, pillW, r.h - 2.0, FromDIP(7));
                }
                else if (hov)
                {
                    gc->SetBrush(wxBrush(pal.btnHoverBg));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(padX, r.y + 1.0, pillW, r.h - 2.0, FromDIP(7));
                }
                // Category color indicator dot
                gc->SetBrush(wxBrush(accent));
                gc->SetPen(*wxTRANSPARENT_PEN);
                const double dotR = sel ? FromDIP(4) : FromDIP(3);
                gc->DrawEllipse(padX + FromDIP(10) - dotR, r.y + 0.5 * r.h - dotR, 2.0 * dotR, 2.0 * dotR);

                gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL,
                                   sel ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL),
                            sel ? pal.textPrimary : pal.textToolbarIdle);
                double tw = 0, th = 0;
                const wxString ws = Wx(r.text);
                gc->GetTextExtent(ws, &tw, &th);
                gc->DrawText(ws, padX + FromDIP(22), r.y + 0.5 * (r.h - th));
            }
        }
    }

    LIXTEEN_THEME_MODE     m_mode = LIXTEEN_THEME_MODE::DARK;
    std::function<void(int)> m_onSelect;
    int                    m_selectedToolIdx = 0;
    int                    m_hoverRow = -1;
    std::string            m_filterLow;
    std::vector<NavRow>    m_rows;
};

// ============================================================================
// High-Clarity Vector Schematic / Stackup / Live Curve Canvas
// ============================================================================
struct CalcVisualState
{
    std::string tool_id;
    int         solve_mode  = 0;
    int         variant_idx = 0;
    std::string target_sym;   // Highlighted component symbol when reverse-solving (e.g. "R", "C", "Rtop", "W")
    // Live annotations printed right on schematic symbols
    std::string val_a, val_b, val_c, val_d, val_e, val_f;
    // Right-hand formula & symbol definitions
    std::string formula_title;
    std::vector<std::string> formulas;
    std::vector<std::pair<std::string, std::string>> sym_defs;
    std::string engineering_tip;

    // Optional live curve plot on right side
    enum class PlotKind { None, RcStep, FilterBode, PiBpfS21 };
    PlotKind            plot_kind = PlotKind::None;
    std::vector<double> x_data;
    std::vector<double> y1_data;
    std::vector<double> y2_data;
    double              mark_x = 0.0;
    double              mark_y = 0.0;
    double              mark_x2 = 0.0;
    double              mark_x3 = 0.0;
    std::string         x_unit;
    std::string         y_unit;
    std::string         plot_caption;
};

class CalcVisualCanvas : public wxPanel
{
public:
    explicit CalcVisualCanvas(wxWindow* aParent) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(680, 268)));
        Bind(wxEVT_PAINT, &CalcVisualCanvas::onPaint, this);
    }

    void SetThemeMode(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        Refresh(false);
    }

    void SetState(const CalcVisualState& aSt)
    {
        m_st = aSt;
        Refresh(false);
    }

private:
    // Crisp CAD Schematic Vector Primitives
    wxColour wireCol(const MacThemePalette& pal) const
    {
        return pal.dark ? wxColour(110, 178, 255) : wxColour(26, 78, 152);
    }
    wxColour bodyCol(const MacThemePalette& pal) const
    {
        return pal.dark ? wxColour(238, 194, 118) : wxColour(156, 48, 36);
    }
    wxColour targetCol(const MacThemePalette& pal) const
    {
        return pal.dark ? wxColour(56, 214, 172) : wxColour(10, 134, 100);
    }
    wxColour dimCol(const MacThemePalette& pal) const
    {
        return pal.dark ? wxColour(148, 163, 184) : wxColour(82, 96, 114);
    }

    bool isTarget(const std::string& sym) const
    {
        return !m_st.target_sym.empty() && m_st.target_sym == sym;
    }

    void drawTargetGlow(wxGraphicsContext* gc, double x, double y, double w, double h, const MacThemePalette& pal) const
    {
        const wxColour tc = targetCol(pal);
        gc->SetBrush(wxBrush(wxColour(tc.Red(), tc.Green(), tc.Blue(), pal.dark ? 32 : 24)));
        wxPen p(tc, 1.4, wxPENSTYLE_SHORT_DASH);
        gc->SetPen(p);
        gc->DrawRoundedRectangle(x, y, w, h, 6.0);
    }

    void drawWire(wxGraphicsContext* gc, double x1, double y1, double x2, double y2, const MacThemePalette& pal) const
    {
        gc->SetPen(wxPen(wireCol(pal), 2.0));
        gc->StrokeLine(x1, y1, x2, y2);
    }

    void drawDot(wxGraphicsContext* gc, double x, double y, const MacThemePalette& pal, double r = 3.2) const
    {
        gc->SetBrush(wxBrush(wireCol(pal)));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawEllipse(x - r, y - r, 2 * r, 2 * r);
    }

    void drawPort(wxGraphicsContext* gc, double x, double y, const std::string& lbl, bool labelLeft, const MacThemePalette& pal) const
    {
        gc->SetBrush(wxBrush(pal.cardBg));
        gc->SetPen(wxPen(wireCol(pal), 2.0));
        gc->DrawEllipse(x - 4.0, y - 4.0, 8.0, 8.0);
        gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
        if (labelLeft) DrawRightText(gc, lbl, x - 9.0, y);
        else
        {
            double tw = 0, th = 0;
            gc->GetTextExtent(Wx(lbl), &tw, &th);
            gc->DrawText(Wx(lbl), x + 9.0, y - 0.5 * th);
        }
    }

    void drawGround(wxGraphicsContext* gc, double x, double y, const MacThemePalette& pal) const
    {
        gc->SetPen(wxPen(bodyCol(pal), 2.0));
        gc->StrokeLine(x, y, x, y + 10.0);
        gc->StrokeLine(x - 11.0, y + 10.0, x + 11.0, y + 10.0);
        gc->StrokeLine(x - 7.0, y + 15.0, x + 7.0, y + 15.0);
        gc->StrokeLine(x - 3.0, y + 20.0, x + 3.0, y + 20.0);
    }

    void drawResistorH(wxGraphicsContext* gc, double cx, double cy, double len,
                       const std::string& sym, const std::string& val, const MacThemePalette& pal) const
    {
        const double bw = 38.0, bh = 14.0;
        const bool hl = isTarget(sym);
        if (hl) drawTargetGlow(gc, cx - 0.5 * bw - 8, cy - 28, bw + 16, 56, pal);
        drawWire(gc, cx - 0.5 * len, cy, cx - 0.5 * bw, cy, pal);
        drawWire(gc, cx + 0.5 * bw, cy, cx + 0.5 * len, cy, pal);
        gc->SetBrush(wxBrush(pal.dark ? wxColour(36, 44, 58) : wxColour(255, 250, 240)));
        gc->SetPen(wxPen(hl ? targetCol(pal) : bodyCol(pal), 2.0));
        gc->DrawRoundedRectangle(cx - 0.5 * bw, cy - 0.5 * bh, bw, bh, 2.0);
        gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD),
                    hl ? targetCol(pal) : pal.textPrimary);
        DrawCenteredText(gc, sym, cx, cy - 17.0);
        if (!val.empty())
        {
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL),
                        hl ? targetCol(pal) : dimCol(pal));
            DrawCenteredText(gc, val, cx, cy + 17.0);
        }
    }

    void drawResistorV(wxGraphicsContext* gc, double cx, double cy, double len,
                       const std::string& sym, const std::string& val, bool labelRight, const MacThemePalette& pal) const
    {
        const double bw = 14.0, bh = 36.0;
        const bool hl = isTarget(sym);
        if (hl) drawTargetGlow(gc, cx - 14, cy - 0.5 * bh - 6, labelRight ? 92 : 28, bh + 12, pal);
        drawWire(gc, cx, cy - 0.5 * len, cx, cy - 0.5 * bh, pal);
        drawWire(gc, cx, cy + 0.5 * bh, cx, cy + 0.5 * len, pal);
        gc->SetBrush(wxBrush(pal.dark ? wxColour(36, 44, 58) : wxColour(255, 250, 240)));
        gc->SetPen(wxPen(hl ? targetCol(pal) : bodyCol(pal), 2.0));
        gc->DrawRoundedRectangle(cx - 0.5 * bw, cy - 0.5 * bh, bw, bh, 2.0);
        const wxColour c1 = hl ? targetCol(pal) : pal.textPrimary;
        const wxColour c2 = hl ? targetCol(pal) : dimCol(pal);
        if (labelRight)
        {
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), c1);
            gc->DrawText(Wx(sym), cx + 13.0, cy - 13.0);
            if (!val.empty())
            {
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), c2);
                gc->DrawText(Wx(val), cx + 13.0, cy + 2.0);
            }
        }
        else
        {
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), c1);
            DrawRightText(gc, sym, cx - 13.0, cy - 6.0);
            if (!val.empty())
            {
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), c2);
                DrawRightText(gc, val, cx - 13.0, cy + 9.0);
            }
        }
    }

    void drawCapH(wxGraphicsContext* gc, double cx, double cy, double len,
                  const std::string& sym, const std::string& val, const MacThemePalette& pal) const
    {
        const double gap = 7.0, ph = 22.0;
        const bool hl = isTarget(sym);
        if (hl) drawTargetGlow(gc, cx - 22, cy - 28, 44, 56, pal);
        drawWire(gc, cx - 0.5 * len, cy, cx - 0.5 * gap, cy, pal);
        drawWire(gc, cx + 0.5 * gap, cy, cx + 0.5 * len, cy, pal);
        gc->SetPen(wxPen(hl ? targetCol(pal) : bodyCol(pal), 2.6));
        gc->StrokeLine(cx - 0.5 * gap, cy - 0.5 * ph, cx - 0.5 * gap, cy + 0.5 * ph);
        gc->StrokeLine(cx + 0.5 * gap, cy - 0.5 * ph, cx + 0.5 * gap, cy + 0.5 * ph);
        gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD),
                    hl ? targetCol(pal) : pal.textPrimary);
        DrawCenteredText(gc, sym, cx, cy - 20.0);
        if (!val.empty())
        {
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL),
                        hl ? targetCol(pal) : dimCol(pal));
            DrawCenteredText(gc, val, cx, cy + 20.0);
        }
    }

    void drawCapV(wxGraphicsContext* gc, double cx, double cy, double len,
                  const std::string& sym, const std::string& val, bool labelRight, const MacThemePalette& pal) const
    {
        const double gap = 7.0, pw = 22.0;
        const bool hl = isTarget(sym);
        if (hl) drawTargetGlow(gc, cx - 16, cy - 20, labelRight ? 90 : 32, 40, pal);
        drawWire(gc, cx, cy - 0.5 * len, cx, cy - 0.5 * gap, pal);
        drawWire(gc, cx, cy + 0.5 * gap, cx, cy + 0.5 * len, pal);
        gc->SetPen(wxPen(hl ? targetCol(pal) : bodyCol(pal), 2.6));
        gc->StrokeLine(cx - 0.5 * pw, cy - 0.5 * gap, cx + 0.5 * pw, cy - 0.5 * gap);
        gc->StrokeLine(cx - 0.5 * pw, cy + 0.5 * gap, cx + 0.5 * pw, cy + 0.5 * gap);
        const wxColour c1 = hl ? targetCol(pal) : pal.textPrimary;
        const wxColour c2 = hl ? targetCol(pal) : dimCol(pal);
        if (labelRight)
        {
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), c1);
            gc->DrawText(Wx(sym), cx + 16.0, cy - 12.0);
            if (!val.empty())
            {
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), c2);
                gc->DrawText(Wx(val), cx + 16.0, cy + 3.0);
            }
        }
        else
        {
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), c1);
            DrawRightText(gc, sym, cx - 16.0, cy - 6.0);
            if (!val.empty())
            {
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), c2);
                DrawRightText(gc, val, cx - 16.0, cy + 9.0);
            }
        }
    }

    void drawInductorH(wxGraphicsContext* gc, double cx, double cy, double len,
                       const std::string& sym, const std::string& val, const MacThemePalette& pal) const
    {
        const double bw = 40.0;
        const int loops = 4;
        const double r = (bw / loops) * 0.5;
        const bool hl = isTarget(sym);
        if (hl) drawTargetGlow(gc, cx - 0.5 * bw - 8, cy - 28, bw + 16, 54, pal);
        drawWire(gc, cx - 0.5 * len, cy, cx - 0.5 * bw, cy, pal);
        drawWire(gc, cx + 0.5 * bw, cy, cx + 0.5 * len, cy, pal);
        gc->SetPen(wxPen(hl ? targetCol(pal) : bodyCol(pal), 2.0));
        wxGraphicsPath path = gc->CreatePath();
        for (int i = 0; i < loops; ++i)
        {
            const double lx = cx - 0.5 * bw + (2 * i + 1) * r;
            path.AddArc(lx, cy, r, kPi, 0.0, true);
        }
        gc->StrokePath(path);
        gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD),
                    hl ? targetCol(pal) : pal.textPrimary);
        DrawCenteredText(gc, sym, cx, cy - 18.0);
        if (!val.empty())
        {
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL),
                        hl ? targetCol(pal) : dimCol(pal));
            DrawCenteredText(gc, val, cx, cy + 16.0);
        }
    }

    void drawInductorV(wxGraphicsContext* gc, double cx, double cy, double len,
                       const std::string& sym, const std::string& val, bool labelRight, const MacThemePalette& pal) const
    {
        const double bh = 36.0;
        const int loops = 4;
        const double r = (bh / loops) * 0.5;
        const bool hl = isTarget(sym);
        if (hl) drawTargetGlow(gc, cx - 14, cy - 0.5 * bh - 6, labelRight ? 84 : 28, bh + 12, pal);
        drawWire(gc, cx, cy - 0.5 * len, cx, cy - 0.5 * bh, pal);
        drawWire(gc, cx, cy + 0.5 * bh, cx, cy + 0.5 * len, pal);
        gc->SetPen(wxPen(hl ? targetCol(pal) : bodyCol(pal), 2.0));
        wxGraphicsPath path = gc->CreatePath();
        for (int i = 0; i < loops; ++i)
        {
            const double ly = cy - 0.5 * bh + (2 * i + 1) * r;
            path.AddArc(cx, ly, r, -0.5 * kPi, 0.5 * kPi, true);
        }
        gc->StrokePath(path);
        const wxColour c1 = hl ? targetCol(pal) : pal.textPrimary;
        const wxColour c2 = hl ? targetCol(pal) : dimCol(pal);
        if (labelRight)
        {
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), c1);
            gc->DrawText(Wx(sym), cx + 11.0, cy - 12.0);
            if (!val.empty())
            {
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), c2);
                gc->DrawText(Wx(val), cx + 11.0, cy + 3.0);
            }
        }
        else
        {
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), c1);
            DrawRightText(gc, sym, cx - 10.0, cy - 6.0);
            if (!val.empty())
            {
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), c2);
                DrawRightText(gc, val, cx - 10.0, cy + 9.0);
            }
        }
    }

    void drawSchematicPanel(wxGraphicsContext* gc, double x, double y, double w, double h, const MacThemePalette& pal) const
    {
        // Technical blueprint / engineering paper card backdrop
        const wxColour bg = pal.dark ? wxColour(16, 22, 31) : wxColour(248, 250, 253);
        gc->SetBrush(wxBrush(bg));
        gc->SetPen(wxPen(pal.hairline, 1.0));
        gc->DrawRoundedRectangle(x, y, w, h, 8.0);

        // Subtle engineering dot/grid lines
        gc->SetPen(wxPen(pal.dark ? wxColour(255, 255, 255, 11) : wxColour(15, 23, 42, 11), 1.0));
        for (double gx = x + 20.0; gx < x + w - 8.0; gx += 20.0) gc->StrokeLine(gx, y + 26.0, gx, y + h - 8.0);
        for (double gy = y + 32.0; gy < y + h - 8.0; gy += 20.0) gc->StrokeLine(x + 8.0, gy, x + w - 8.0, gy);

        gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textSecondary);
        gc->DrawText(Wx("参考拓扑与参数模型定义"), x + 12.0, y + 8.0);

        const double cx = x + 0.5 * w;
        const double cy = y + 0.55 * h;
        const std::string& id = m_st.tool_id;

        if (id == "rc_delay")
        {
            const double yTop = cy - 28.0;
            const double yBot = cy + 54.0;
            drawPort(gc, cx - 125, yTop, "Vin (" + m_st.val_c + ")", true, pal);
            drawResistorH(gc, cx - 48, yTop, 110, "R", m_st.val_a, pal);
            drawWire(gc, cx + 7, yTop, cx + 115, yTop, pal);
            drawDot(gc, cx + 32, yTop, pal);
            drawPort(gc, cx + 115, yTop, "Vout(t)", false, pal);
            drawCapV(gc, cx + 32, cy + 12, 80, "C", m_st.val_b, true, pal);
            drawGround(gc, cx + 32, yBot, pal);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), targetCol(pal));
            DrawCenteredText(gc, "触发阈值 Vth = " + m_st.val_d + "  |  延迟 t = " + m_st.val_e, cx, y + h - 18.0);
        }
        else if (id == "crystal_load_cap")
        {
            // MCU box on left — pins routed above capacitor labels for zero wire-text overlap
            const double mcuX = cx - 166, mcuY = cy - 48, mcuW = 74, mcuH = 68;
            gc->SetBrush(wxBrush(pal.dark ? wxColour(32, 42, 58) : wxColour(236, 243, 252)));
            gc->SetPen(wxPen(bodyCol(pal), 1.8));
            gc->DrawRoundedRectangle(mcuX, mcuY, mcuW, mcuH, 5.0);
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
            gc->DrawText(Wx("MCU"), mcuX + 8, cy - 22);
            gc->SetFont(wxFont(7, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), dimCol(pal));
            DrawRightText(gc, "OSC_IN", mcuX + mcuW - 5, cy - 32);
            DrawRightText(gc, "OSC_OUT", mcuX + mcuW - 5, cy - 6);

            // Wires from MCU to crystal
            const double xL = cx - 14, xR = cx + 92, yIn = cy - 32, yOut = cy - 6;
            const double yXtal = cy - 52;
            drawWire(gc, mcuX + mcuW, yIn, xL, yIn, pal);
            drawWire(gc, mcuX + mcuW, yOut, xR, yOut, pal);
            drawWire(gc, xL, yIn, xL, yXtal, pal);
            drawWire(gc, xR, yOut, xR, yXtal, pal);
            drawDot(gc, xL, yIn, pal);
            drawDot(gc, xR, yOut, pal);

            // Crystal resonator between (xL, yXtal) and (xR, yXtal)
            const double xMid = 0.5 * (xL + xR);
            drawWire(gc, xL, yXtal, xMid - 14, yXtal, pal);
            drawWire(gc, xMid + 14, yXtal, xR, yXtal, pal);
            gc->SetPen(wxPen(bodyCol(pal), 2.2));
            gc->StrokeLine(xMid - 14, yXtal - 12, xMid - 14, yXtal + 12);
            gc->StrokeLine(xMid + 14, yXtal - 12, xMid + 14, yXtal + 12);
            gc->SetBrush(wxBrush(pal.dark ? wxColour(42, 54, 72) : wxColour(254, 243, 199)));
            gc->DrawRectangle(xMid - 8, yXtal - 10, 16, 20);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
            DrawCenteredText(gc, "Y1 (" + m_st.val_d + ")", xMid, yXtal - 20);

            // C1 & C2 symmetrically below yOut to GND
            drawWire(gc, xL, yIn, xL, cy + 4, pal);
            drawWire(gc, xR, yOut, xR, cy + 4, pal);
            drawCapV(gc, xL, cy + 28, 48, "C1", m_st.val_a, false, pal);
            drawCapV(gc, xR, cy + 28, 48, "C2", m_st.val_b, true, pal);
            drawWire(gc, xL, cy + 52, xR, cy + 52, pal);
            drawDot(gc, xMid, cy + 52, pal);
            drawGround(gc, xMid, cy + 52, pal);

            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), targetCol(pal));
            DrawCenteredText(gc, "板级寄生 Cstray = " + m_st.val_c + "  |  等效 CL = " + m_st.val_e, cx, y + h - 16.0);
        }
        else if (id == "resistor_divider")
        {
            const double xMain = cx - 25, yTop = cy - 66, yMid = cy - 2, yBot = cy + 62;
            drawPort(gc, xMain - 55, yTop, "Vin (" + m_st.val_c + ")", true, pal);
            drawWire(gc, xMain - 55, yTop, xMain, yTop, pal);
            drawResistorV(gc, xMain, 0.5 * (yTop + yMid), 64, "R1", m_st.val_a, false, pal);
            drawDot(gc, xMain, yMid, pal);
            drawResistorV(gc, xMain, 0.5 * (yMid + yBot), 64, "R2", m_st.val_b, false, pal);
            drawGround(gc, xMain, yBot, pal);

            drawWire(gc, xMain, yMid, xMain + 95, yMid, pal);
            drawPort(gc, xMain + 95, yMid, "Vout (" + m_st.val_d + ")", false, pal);
            // Dashed optional RL
            if (!m_st.val_e.empty() && m_st.val_e != "开路")
            {
                drawDot(gc, xMain + 55, yMid, pal);
                drawResistorV(gc, xMain + 55, 0.5 * (yMid + yBot), 64, "RL", m_st.val_e, true, pal);
                drawGround(gc, xMain + 55, yBot, pal);
            }
        }
        else if (id == "parallel_resistor")
        {
            const double yTop = cy - 42, yBot = cy + 44;
            const int n = std::clamp(m_st.variant_idx + 2, 2, 4);
            const double span = (n - 1) * 72.0;
            const double x0 = cx - 0.5 * span;
            drawPort(gc, x0 - 46, yTop, "A", true, pal);
            drawWire(gc, x0 - 46, yTop, x0 + span + 42, yTop, pal);
            drawWire(gc, x0, yBot, x0 + span + 42, yBot, pal);
            drawPort(gc, x0 + span + 42, yTop, "Req = " + m_st.val_e, false, pal);
            drawGround(gc, cx, yBot, pal);
            const std::string syms[4] = {"R1", "R2", "R3", "R4"};
            const std::string vals[4] = {m_st.val_a, m_st.val_b, m_st.val_c, m_st.val_d};
            for (int i = 0; i < n; ++i)
            {
                const double bx = x0 + i * 72.0;
                drawDot(gc, bx, yTop, pal);
                drawDot(gc, bx, yBot, pal);
                drawResistorV(gc, bx, 0.5 * (yTop + yBot), yBot - yTop, syms[i], vals[i], true, pal);
            }
        }
        else if (id == "parallel_capacitor")
        {
            const bool serMode = (m_st.solve_mode == 2);
            if (serMode)
            {
                drawPort(gc, cx - 125, cy, "A", true, pal);
                drawCapH(gc, cx - 55, cy, 140, "C1", m_st.val_a, pal);
                drawCapH(gc, cx + 55, cy, 140, "C2", m_st.val_b, pal);
                drawPort(gc, cx + 125, cy, "B", false, pal);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), targetCol(pal));
                DrawCenteredText(gc, "串联等效 Cser = " + m_st.val_e, cx, y + h - 22.0);
            }
            else
            {
                const double yTop = cy - 40, yBot = cy + 42;
                drawPort(gc, cx - 120, yTop, "A", true, pal);
                drawWire(gc, cx - 120, yTop, cx + 115, yTop, pal);
                drawWire(gc, cx - 65, yBot, cx + 115, yBot, pal);
                drawGround(gc, cx, yBot, pal);
                drawDot(gc, cx - 65, yTop, pal); drawDot(gc, cx - 65, yBot, pal);
                drawDot(gc, cx + 45, yTop, pal); drawDot(gc, cx + 45, yBot, pal);
                drawCapV(gc, cx - 65, 0.5 * (yTop + yBot), yBot - yTop, "C1", m_st.val_a, true, pal);
                drawCapV(gc, cx + 45, 0.5 * (yTop + yBot), yBot - yTop, "C2", m_st.val_b, true, pal);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), targetCol(pal));
                DrawCenteredText(gc, "并联总容 Cpar = " + m_st.val_e + "  |  串联 Cser = " + m_st.val_f, cx, y + h - 18.0);
            }
        }
        else if (id == "led_i2c_resistor")
        {
            if (m_st.solve_mode == 2)  // I2C Pullup
            {
                const double yVdd = cy - 58, yBus = cy + 6, yGnd = cy + 62;
                drawPort(gc, cx - 90, yVdd, "VDD (" + m_st.val_a + ")", true, pal);
                drawWire(gc, cx - 90, yVdd, cx - 20, yVdd, pal);
                drawResistorV(gc, cx - 20, 0.5 * (yVdd + yBus), yBus - yVdd, "Rp", m_st.val_b, true, pal);
                drawWire(gc, cx - 110, yBus, cx + 115, yBus, pal);
                drawDot(gc, cx - 20, yBus, pal);
                drawDot(gc, cx + 60, yBus, pal);
                drawPort(gc, cx + 115, yBus, "SDA / SCL", false, pal);
                drawCapV(gc, cx + 60, 0.5 * (yBus + yGnd), yGnd - yBus, "Cbus", m_st.val_c, true, pal);
                drawGround(gc, cx + 60, yGnd, pal);
            }
            else  // LED series resistor
            {
                const double yTop = cy - 20;
                drawPort(gc, cx - 135, yTop, "Vs (" + m_st.val_a + ")", true, pal);
                drawResistorH(gc, cx - 55, yTop, 110, "R", m_st.val_b, pal);
                drawWire(gc, cx, yTop, cx + 42, yTop, pal);
                // LED diode triangle + bar + arrows
                gc->SetBrush(wxBrush(pal.accentRed));
                gc->SetPen(wxPen(bodyCol(pal), 2.0));
                wxPoint2DDouble tri[4] = {{cx + 42, yTop - 12}, {cx + 42, yTop + 12}, {cx + 66, yTop}, {cx + 42, yTop - 12}};
                gc->DrawLines(4, tri);
                gc->StrokeLine(cx + 66, yTop - 12, cx + 66, yTop + 12);
                gc->SetPen(wxPen(pal.accentAmber, 1.5));
                gc->StrokeLine(cx + 50, yTop - 16, cx + 60, yTop - 26);
                gc->StrokeLine(cx + 58, yTop - 14, cx + 68, yTop - 24);
                drawWire(gc, cx + 66, yTop, cx + 100, yTop, pal);
                drawWire(gc, cx + 100, yTop, cx + 100, yTop + 42, pal);
                drawGround(gc, cx + 100, yTop + 42, pal);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
                DrawCenteredText(gc, "Vf=" + m_st.val_c + " · If=" + m_st.val_d, cx + 52, yTop + 26);
            }
        }
        else if (id == "lc_resonance")
        {
            const double yTop = cy - 42, yBot = cy + 44;
            drawPort(gc, cx - 125, yTop, "IN", true, pal);
            drawWire(gc, cx - 125, yTop, cx + 115, yTop, pal);
            drawWire(gc, cx - 55, yBot, cx + 115, yBot, pal);
            drawDot(gc, cx - 55, yTop, pal); drawDot(gc, cx - 55, yBot, pal);
            drawDot(gc, cx + 45, yTop, pal); drawDot(gc, cx + 45, yBot, pal);
            drawInductorV(gc, cx - 55, 0.5 * (yTop + yBot), yBot - yTop, "L", m_st.val_a, false, pal);
            drawCapV(gc, cx + 45, 0.5 * (yTop + yBot), yBot - yTop, "C", m_st.val_b, true, pal);
            drawGround(gc, cx - 5, yBot, pal);
            drawPort(gc, cx + 115, yTop, "f0=" + m_st.val_c, false, pal);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), targetCol(pal));
            DrawCenteredText(gc, "特性阻抗 Z0 = " + m_st.val_d + "  |  Q = " + m_st.val_e, cx, y + h - 18.0);
        }
        else if (id == "rc_rl_filter")
        {
            const double yTop = cy - 28, yBot = cy + 54;
            drawPort(gc, cx - 130, yTop, "Vin", true, pal);
            if (m_st.variant_idx == 0)  // RC LPF
            {
                drawResistorH(gc, cx - 45, yTop, 120, "R", m_st.val_a, pal);
                drawCapV(gc, cx + 35, cy + 12, 82, "C", m_st.val_b, true, pal);
            }
            else if (m_st.variant_idx == 1)  // RC HPF
            {
                drawCapH(gc, cx - 45, yTop, 120, "C", m_st.val_b, pal);
                drawResistorV(gc, cx + 35, cy + 12, 82, "R", m_st.val_a, true, pal);
            }
            else if (m_st.variant_idx == 2)  // RL LPF
            {
                drawInductorH(gc, cx - 45, yTop, 120, "L", m_st.val_c, pal);
                drawResistorV(gc, cx + 35, cy + 12, 82, "R", m_st.val_a, true, pal);
            }
            else  // RL HPF
            {
                drawResistorH(gc, cx - 45, yTop, 120, "R", m_st.val_a, pal);
                drawInductorV(gc, cx + 35, cy + 12, 82, "L", m_st.val_c, true, pal);
            }
            drawWire(gc, cx + 15, yTop, cx + 120, yTop, pal);
            drawDot(gc, cx + 35, yTop, pal);
            drawPort(gc, cx + 120, yTop, "Vout", false, pal);
            drawGround(gc, cx + 35, yBot, pal);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), targetCol(pal));
            DrawCenteredText(gc, "截止频率 fc (-3dB) = " + m_st.val_d, cx, y + h - 18.0);
        }
        else if (id == "pi_bandpass_filter")
        {
            // Crystal-clear 3rd-order Pi-Type Bandpass Filter with generous Ls / Cs label separation
            const double yTop = cy - 42, yBot = cy + 46;
            const double x1L = cx - 146, x1R = cx - 104;
            const double x2L = cx + 104, x2R = cx + 146;

            drawPort(gc, cx - 178, yTop, "P1", true, pal);
            drawWire(gc, cx - 178, yTop, cx - 80, yTop, pal);
            drawInductorH(gc, cx - 42, yTop, 76, "Ls", m_st.val_c, pal);
            drawCapH(gc, cx + 42, yTop, 76, "Cs", m_st.val_d, pal);
            drawWire(gc, cx + 80, yTop, cx + 178, yTop, pal);
            drawPort(gc, cx + 178, yTop, "P2", false, pal);

            // Left shunt parallel resonator Cp1 || Lp1
            drawDot(gc, x1L, yTop, pal); drawDot(gc, x1R, yTop, pal);
            drawCapV(gc, x1L, 0.5 * (yTop + yBot), yBot - yTop, "Cp1", m_st.val_a, false, pal);
            drawInductorV(gc, x1R, 0.5 * (yTop + yBot), yBot - yTop, "Lp1", m_st.val_b, true, pal);
            drawWire(gc, x1L, yBot, x1R, yBot, pal);
            drawGround(gc, 0.5 * (x1L + x1R), yBot, pal);

            // Right shunt parallel resonator Cp2 || Lp2
            drawDot(gc, x2L, yTop, pal); drawDot(gc, x2R, yTop, pal);
            drawInductorV(gc, x2L, 0.5 * (yTop + yBot), yBot - yTop, "Lp2", m_st.val_f, false, pal);
            drawCapV(gc, x2R, 0.5 * (yTop + yBot), yBot - yTop, "Cp2", m_st.val_e, true, pal);
            drawWire(gc, x2L, yBot, x2R, yBot, pal);
            drawGround(gc, 0.5 * (x2L + x2R), yBot, pal);
        }
        else if (id == "dcdc_fb_divider")
        {
            // DC-DC IC on left -> Vout rail -> Rtop (with Cff) & Rbot -> FB feedback line
            const double icX = cx - 176, icY = cy - 42, icW = 88, icH = 88;
            gc->SetBrush(wxBrush(pal.dark ? wxColour(32, 42, 58) : wxColour(236, 243, 252)));
            gc->SetPen(wxPen(bodyCol(pal), 1.8));
            gc->DrawRoundedRectangle(icX, icY, icW, icH, 5.0);
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
            gc->DrawText(Wx("DC-DC"), icX + 8, cy - 22);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), dimCol(pal));
            DrawRightText(gc, "SW", icX + icW - 6, cy - 28);
            DrawRightText(gc, "FB", icX + icW - 6, cy + 16);
            DrawCenteredText(gc, "Vfb=" + m_st.val_c, icX + 0.5 * icW, cy + 32);

            const double yOut = cy - 58, yFb = cy + 16, yGnd = cy + 72;
            const double xDiv = cx + 48;
            // SW -> L -> Vout
            drawWire(gc, icX + icW, cy - 28, icX + icW + 18, cy - 28, pal);
            drawWire(gc, icX + icW + 18, cy - 28, icX + icW + 18, yOut, pal);
            drawInductorH(gc, cx - 22, yOut, 80, "L", "", pal);
            drawWire(gc, cx + 18, yOut, cx + 135, yOut, pal);
            drawDot(gc, xDiv, yOut, pal);
            drawPort(gc, cx + 135, yOut, "Vout(" + m_st.val_d + ")", false, pal);

            // Rtop & Rbot
            drawResistorV(gc, xDiv, 0.5 * (yOut + yFb), yFb - yOut, "Rtop", m_st.val_a, true, pal);
            drawDot(gc, xDiv, yFb, pal);
            drawResistorV(gc, xDiv, 0.5 * (yFb + yGnd), yGnd - yFb, "Rbot", m_st.val_b, true, pal);
            drawGround(gc, xDiv, yGnd, pal);

            // FB return wire
            drawWire(gc, icX + icW, yFb, xDiv, yFb, pal);

            // Dashed Cff across Rtop
            if (!m_st.val_e.empty() && m_st.val_e != "0 pF")
            {
                const double xCff = xDiv - 36;
                gc->SetPen(wxPen(dimCol(pal), 1.2, wxPENSTYLE_SHORT_DASH));
                gc->StrokeLine(xDiv, yOut + 8, xCff, yOut + 8);
                gc->StrokeLine(xDiv, yFb - 8, xCff, yFb - 8);
                drawCapV(gc, xCff, 0.5 * (yOut + yFb), (yFb - yOut) - 16, "Cff", m_st.val_e, false, pal);
            }
        }
        else if (id == "dcdc_inductor_ripple")
        {
            const bool isBoost = (m_st.variant_idx == 1);
            const double yTop = cy - 24, yBot = cy + 54;
            drawPort(gc, cx - 155, yTop, "Vin (" + m_st.val_a + ")", true, pal);
            if (!isBoost)  // Buck
            {
                // High-side switch box
                gc->SetBrush(wxBrush(pal.dark ? wxColour(36, 46, 62) : wxColour(238, 244, 252)));
                gc->SetPen(wxPen(bodyCol(pal), 1.8));
                gc->DrawRoundedRectangle(cx - 125, yTop - 13, 46, 26, 4.0);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
                DrawCenteredText(gc, "HS-FET", cx - 102, yTop);
                drawWire(gc, cx - 155, yTop, cx - 125, yTop, pal);
                drawWire(gc, cx - 79, yTop, cx - 50, yTop, pal);
                drawDot(gc, cx - 64, yTop, pal);
                // Low-side FET box to GND
                drawWire(gc, cx - 64, yTop, cx - 64, yTop + 18, pal);
                gc->SetBrush(wxBrush(pal.dark ? wxColour(36, 46, 62) : wxColour(238, 244, 252)));
                gc->SetPen(wxPen(bodyCol(pal), 1.5));
                gc->DrawRoundedRectangle(cx - 82, yTop + 18, 36, 24, 4.0);
                DrawCenteredText(gc, "LS", cx - 64, yTop + 30);
                drawWire(gc, cx - 64, yTop + 42, cx - 64, yBot, pal);
                drawGround(gc, cx - 64, yBot, pal);

                drawInductorH(gc, cx - 5, yTop, 90, "L", m_st.val_c, pal);
                drawWire(gc, cx + 40, yTop, cx + 120, yTop, pal);
                drawDot(gc, cx + 70, yTop, pal);
                drawCapV(gc, cx + 70, 0.5 * (yTop + yBot), yBot - yTop, "Cout", m_st.val_d, true, pal);
                drawGround(gc, cx + 70, yBot, pal);
                drawPort(gc, cx + 120, yTop, "Vout(" + m_st.val_b + ")", false, pal);
            }
            else  // Boost
            {
                drawInductorH(gc, cx - 90, yTop, 110, "L", m_st.val_c, pal);
                drawWire(gc, cx - 35, yTop, cx + 12, yTop, pal);
                drawDot(gc, cx - 18, yTop, pal);
                drawWire(gc, cx - 18, yTop, cx - 18, yTop + 18, pal);
                gc->SetBrush(wxBrush(pal.dark ? wxColour(36, 46, 62) : wxColour(238, 244, 252)));
                gc->SetPen(wxPen(bodyCol(pal), 1.6));
                gc->DrawRoundedRectangle(cx - 38, yTop + 18, 40, 24, 4.0);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
                DrawCenteredText(gc, "SW-FET", cx - 18, yTop + 30);
                drawWire(gc, cx - 18, yTop + 42, cx - 18, yBot, pal);
                drawGround(gc, cx - 18, yBot, pal);
                // Diode
                gc->SetBrush(wxBrush(bodyCol(pal)));
                wxPoint2DDouble tri[4] = {{cx + 12, yTop - 10}, {cx + 12, yTop + 10}, {cx + 32, yTop}, {cx + 12, yTop - 10}};
                gc->DrawLines(4, tri);
                gc->StrokeLine(cx + 32, yTop - 10, cx + 32, yTop + 10);
                drawWire(gc, cx + 32, yTop, cx + 120, yTop, pal);
                drawDot(gc, cx + 72, yTop, pal);
                drawCapV(gc, cx + 72, 0.5 * (yTop + yBot), yBot - yTop, "Cout", m_st.val_d, true, pal);
                drawGround(gc, cx + 72, yBot, pal);
                drawPort(gc, cx + 120, yTop, "Vout(" + m_st.val_b + ")", false, pal);
            }
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), targetCol(pal));
            DrawCenteredText(gc, m_st.val_e, cx, y + h - 16.0);
        }
        else if (id == "pcb_impedance")
        {
            // High-clarity PCB Stackup Cross-Section with clear W / S / H / T / Er / GND annotations!
            const bool isDiff = (m_st.variant_idx >= 3);
            const bool isStrip = (m_st.variant_idx == 1 || m_st.variant_idx == 4);
            const bool isGcpw  = (m_st.variant_idx == 2 || m_st.variant_idx == 5);

            const double bx = x + 36.0, bw = w - 72.0;
            const wxColour cuCol(234, 154, 62);
            const wxColour fr4Col = pal.dark ? wxColour(42, 68, 56) : wxColour(188, 214, 184);
            const wxColour smCol  = pal.dark ? wxColour(26, 112, 72, 165) : wxColour(74, 168, 108, 130);
            const wxColour gndCol = pal.dark ? wxColour(186, 124, 52) : wxColour(198, 132, 48);

            const double gndBotY = cy + 52.0;
            const double fr4TopY = isStrip ? (cy - 44.0) : (cy - 10.0);
            const double traceY  = isStrip ? (cy + 2.0)  : (fr4TopY - 12.0);
            const double traceH  = 12.0;

            // Upper GND plane for Stripline
            if (isStrip)
            {
                gc->SetBrush(wxBrush(gndCol));
                gc->SetPen(wxPen(pal.hairline, 1.0));
                gc->DrawRectangle(bx, fr4TopY - 12.0, bw, 12.0);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), wxColour(255, 255, 255));
                DrawCenteredText(gc, "上参考平面 (GND / PWR)", cx, fr4TopY - 6.0);
            }

            // FR4 Dielectric core
            gc->SetBrush(wxBrush(fr4Col));
            gc->SetPen(wxPen(pal.hairline, 1.0));
            gc->DrawRectangle(bx, fr4TopY, bw, gndBotY - fr4TopY);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), pal.textPrimary);
            DrawCenteredText(gc, "FR4 介质  Er = " + m_st.val_d + "  (H = " + m_st.val_c + ")",
                             cx, isStrip ? (gndBotY - 16.0) : (0.5 * (fr4TopY + gndBotY)));

            // Solder mask coat for outer microstrip / GCPW
            if (!isStrip)
            {
                gc->SetBrush(wxBrush(smCol));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRectangle(bx, fr4TopY - 18.0, bw, 18.0);
            }

            // Lower GND Reference Plane
            gc->SetBrush(wxBrush(gndCol));
            gc->SetPen(wxPen(pal.hairline, 1.0));
            gc->DrawRectangle(bx, gndBotY, bw, 13.0);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), wxColour(255, 255, 255));
            DrawCenteredText(gc, "参考地平面 (GND)", cx, gndBotY + 6.5);

            // Signal Trace(s)
            const double trW = isDiff ? 48.0 : 62.0;
            const double trGap = 44.0;
            const bool hlW = isTarget("W");
            auto drawTraceRect = [&](double tx, const std::string& lbl)
            {
                gc->SetBrush(wxBrush(cuCol));
                gc->SetPen(wxPen(hlW ? targetCol(pal) : wxColour(180, 90, 24), hlW ? 2.2 : 1.4));
                gc->DrawRectangle(tx, traceY, trW, traceH);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), wxColour(25, 20, 12));
                DrawCenteredText(gc, lbl, tx + 0.5 * trW, traceY + 0.5 * traceH);
            };
            if (isDiff)
            {
                const double xL = cx - 0.5 * trGap - trW;
                const double xR = cx + 0.5 * trGap;
                drawTraceRect(xL, "D+");
                drawTraceRect(xR, "D-");
                // Clean non-overlapping dimension annotations for W, S, T
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD),
                            hlW ? targetCol(pal) : pal.textPrimary);
                DrawCenteredText(gc, "W=" + m_st.val_a, xL + 0.5 * trW - 8.0, traceY - 15.0);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.accentAmber);
                DrawCenteredText(gc, "S=" + m_st.val_b, cx, traceY - 31.0);
                gc->SetPen(wxPen(pal.accentAmber, 1.2));
                gc->StrokeLine(xL + trW, traceY - 22.0, xR, traceY - 22.0);
                gc->StrokeLine(xL + trW, traceY - 25.0, xL + trW, traceY - 19.0);
                gc->StrokeLine(xR, traceY - 25.0, xR, traceY - 19.0);
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), dimCol(pal));
                DrawCenteredText(gc, "T=" + m_st.val_e, xR + 0.5 * trW + 8.0, traceY - 15.0);
                if (isGcpw)
                {
                    gc->SetBrush(wxBrush(gndCol));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRectangle(bx, traceY, std::max(10.0, xL - bx - 20.0), traceH);
                    gc->DrawRectangle(xR + trW + 20.0, traceY, std::max(10.0, (bx + bw) - (xR + trW + 20.0)), traceH);
                    DrawCenteredText(gc, "GND", bx + 18.0, traceY - 12.0);
                    DrawCenteredText(gc, "GND", bx + bw - 18.0, traceY - 12.0);
                }
            }
            else
            {
                const double tx = cx - 0.5 * trW;
                drawTraceRect(tx, "SIG");
                gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD),
                            hlW ? targetCol(pal) : pal.textPrimary);
                DrawCenteredText(gc, "线宽 W = " + m_st.val_a + "  ·  铜厚 T = " + m_st.val_e, cx, traceY - 16.0);
                if (isGcpw)
                {
                    gc->SetBrush(wxBrush(gndCol));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRectangle(bx, traceY, tx - bx - 26.0, traceH);
                    gc->DrawRectangle(tx + trW + 26.0, traceY, (bx + bw) - (tx + trW + 26.0), traceH);
                    DrawCenteredText(gc, "GND", bx + 24.0, traceY - 12.0);
                    DrawCenteredText(gc, "GND", bx + bw - 24.0, traceY - 12.0);
                }
            }
        }
        else if (id == "pcb_trace_current")
        {
            const bool internal = (m_st.variant_idx == 1);
            const double bx = x + 46.0, bw = w - 92.0;
            const wxColour fr4Col = pal.dark ? wxColour(42, 68, 56) : wxColour(188, 214, 184);
            const wxColour cuCol(234, 154, 62);
            gc->SetBrush(wxBrush(fr4Col));
            gc->SetPen(wxPen(pal.hairline, 1.0));
            gc->DrawRectangle(bx, internal ? (cy - 34.0) : (cy + 2.0), bw, internal ? 76.0 : 42.0);
            const double tw = 110.0, th = 16.0;
            const double ty = internal ? (cy - 4.0) : (cy - 14.0);
            gc->SetBrush(wxBrush(cuCol));
            gc->SetPen(wxPen(isTarget("W") ? targetCol(pal) : wxColour(180, 90, 24), 2.0));
            gc->DrawRectangle(cx - 0.5 * tw, ty, tw, th);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), wxColour(25, 20, 12));
            DrawCenteredText(gc, "I = " + m_st.val_b, cx, ty + 0.5 * th);
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD),
                        isTarget("W") ? targetCol(pal) : pal.textPrimary);
            DrawCenteredText(gc, "线宽 W = " + m_st.val_a + "  ×  铜厚 " + m_st.val_c, cx, ty - 20.0);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), pal.accentAmber);
            DrawCenteredText(gc, (internal ? "内层 FR4 包覆 (散热受限) · " : "外层对流散热 · ") + m_st.val_d, cx, y + h - 18.0);
        }
        else  // unit_converter visual ruler
        {
            const double rx = x + 32.0, rw = w - 64.0, ry = cy - 18.0;
            gc->SetBrush(wxBrush(pal.dark ? wxColour(30, 41, 59) : wxColour(236, 244, 254)));
            gc->SetPen(wxPen(pal.accentBlue, 1.6));
            gc->DrawRoundedRectangle(rx, ry, rw, 44.0, 6.0);
            gc->SetPen(wxPen(pal.accentBlue, 1.2));
            for (int i = 0; i <= 20; ++i)
            {
                const double tx = rx + 14.0 + (rw - 28.0) * (i / 20.0);
                const double th = (i % 5 == 0) ? 14.0 : 7.0;
                gc->StrokeLine(tx, ry, tx, ry + th);
            }
            gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
            DrawCenteredText(gc, m_st.val_a + "  =  " + m_st.val_b + "  =  " + m_st.val_c, cx, ry + 28.0);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), dimCol(pal));
            DrawCenteredText(gc, "1 mm = 39.37 mil  ·  10 mil = 0.254 mm  ·  1 oz ≈ 35 μm", cx, cy + 48.0);
            DrawCenteredText(gc, "0 dBm = 1 mW (50Ω→0.224 Vrms)  ·  FR4 速 ≈ 146 mm/ns", cx, cy + 68.0);
        }
    }

    void drawFormulaOrPlotPanel(wxGraphicsContext* gc, double x, double y, double w, double h, const MacThemePalette& pal) const
    {
        const wxColour bg = pal.dark ? wxColour(17, 23, 33) : wxColour(251, 252, 255);
        gc->SetBrush(wxBrush(bg));
        gc->SetPen(wxPen(pal.hairline, 1.0));
        gc->DrawRoundedRectangle(x, y, w, h, 8.0);
        gc->Clip(x + 2.0, y + 2.0, std::max(10.0, w - 4.0), std::max(10.0, h - 4.0));

        gc->SetFont(wxFont(9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.accentBlue);
        gc->DrawText(Wx(m_st.formula_title.empty() ? "模型公式与符号定义" : m_st.formula_title), x + 12.0, y + 8.0);

        double curY = y + 29.0;
        const double textMaxW = std::max(80.0, w - 24.0);
        for (const auto& f : m_st.formulas)
        {
            gc->SetFont(wxFont(8, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.textPrimary);
            curY += DrawWrappedText(gc, f, x + 12.0, curY, textMaxW, 17.0, 2);
        }

        if (m_st.plot_kind != CalcVisualState::PlotKind::None && m_st.x_data.size() >= 2)
        {
            // Draw crisp real-time physics response curve below the formula!
            const double px = x + 44.0;
            const double py = curY + 8.0;
            const double pw = std::max(80.0, w - 58.0);
            const double ph = std::max(58.0, (y + h - 30.0) - py);

            gc->SetBrush(wxBrush(pal.dark ? wxColour(12, 17, 24) : wxColour(244, 247, 252)));
            gc->SetPen(wxPen(pal.hairline, 1.0));
            gc->DrawRectangle(px, py, pw, ph);

            double xMin = m_st.x_data.front(), xMax = m_st.x_data.back();
            double yMin = 0.0, yMax = 1.0;
            const bool logX = (m_st.plot_kind == CalcVisualState::PlotKind::FilterBode);

            if (m_st.plot_kind == CalcVisualState::PlotKind::RcStep)
            {
                yMin = 0.0;
                yMax = 1.0;
                for (double v : m_st.y1_data) yMax = std::max(yMax, v * 1.12);
            }
            else if (m_st.plot_kind == CalcVisualState::PlotKind::FilterBode)
            {
                yMin = -36.0; yMax = 2.0;
            }
            else  // PiBpfS21
            {
                yMin = -50.0; yMax = 2.0;
            }

            auto mapX = [&](double xv) -> double
            {
                double t = 0.0;
                if (logX)
                {
                    const double l0 = std::log10(std::max(1e-6, xMin));
                    const double l1 = std::log10(std::max(l0 + 1e-6, xMax));
                    t = (std::log10(std::max(1e-6, xv)) - l0) / std::max(1e-9, l1 - l0);
                }
                else
                {
                    t = (xv - xMin) / std::max(1e-12, xMax - xMin);
                }
                return px + std::clamp(t, 0.0, 1.0) * pw;
            };
            auto mapY = [&](double yv) -> double
            {
                const double t = (yv - yMin) / std::max(1e-9, yMax - yMin);
                return py + ph - std::clamp(t, 0.0, 1.0) * ph;
            };

            // Grid lines + ticks
            gc->SetPen(wxPen(pal.dark ? wxColour(255, 255, 255, 18) : wxColour(0, 0, 0, 18), 1.0));
            for (int k = 1; k < 4; ++k)
            {
                const double gy = py + ph * (k / 4.0);
                gc->StrokeLine(px, gy, px + pw, gy);
            }
            gc->SetFont(wxFont(7, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), dimCol(pal));
            DrawRightText(gc, FmtNum(yMax, 1), px - 4.0, py + 4.0);
            DrawRightText(gc, FmtNum(yMin, 1), px - 4.0, py + ph - 3.0);
            // Place caption cleanly below plot box so it never overlaps the curve peak
            gc->DrawText(Wx(m_st.plot_caption), px, py + ph + 5.0);

            // Reference line (-3 dB for filters, or Vth for RC step)
            if (m_st.plot_kind == CalcVisualState::PlotKind::RcStep && m_st.mark_y > 0.0)
            {
                const double my = mapY(m_st.mark_y);
                const double mx = mapX(m_st.mark_x);
                gc->SetPen(wxPen(pal.accentAmber, 1.2, wxPENSTYLE_SHORT_DASH));
                gc->StrokeLine(px, my, px + pw, my);
                gc->StrokeLine(mx, py, mx, py + ph);
            }
            else if (m_st.plot_kind == CalcVisualState::PlotKind::FilterBode ||
                     m_st.plot_kind == CalcVisualState::PlotKind::PiBpfS21)
            {
                const double y3 = mapY(-3.01);
                gc->SetPen(wxPen(pal.accentRed, 1.1, wxPENSTYLE_SHORT_DASH));
                gc->StrokeLine(px, y3, px + pw, y3);
                if (m_st.mark_x > 0.0)
                {
                    const double mx = mapX(m_st.mark_x);
                    gc->SetPen(wxPen(pal.accentAmber, 1.1, wxPENSTYLE_DOT));
                    gc->StrokeLine(mx, py, mx, py + ph);
                }
            }

            // Secondary curve S11 (if Pi BPF)
            if (m_st.y2_data.size() == m_st.x_data.size())
            {
                gc->SetPen(wxPen(wxColour(251, 146, 60), 1.4));
                wxGraphicsPath p2 = gc->CreatePath();
                p2.MoveToPoint(mapX(m_st.x_data[0]), mapY(m_st.y2_data[0]));
                for (std::size_t i = 1; i < m_st.x_data.size(); ++i)
                    p2.AddLineToPoint(mapX(m_st.x_data[i]), mapY(m_st.y2_data[i]));
                gc->StrokePath(p2);
            }

            // Primary response curve
            gc->SetPen(wxPen(targetCol(pal), 2.1));
            wxGraphicsPath p1 = gc->CreatePath();
            p1.MoveToPoint(mapX(m_st.x_data[0]), mapY(m_st.y1_data[0]));
            for (std::size_t i = 1; i < m_st.x_data.size(); ++i)
                p1.AddLineToPoint(mapX(m_st.x_data[i]), mapY(m_st.y1_data[i]));
            gc->StrokePath(p1);

            if (m_st.plot_kind == CalcVisualState::PlotKind::RcStep && m_st.mark_x > 0.0)
            {
                gc->SetBrush(wxBrush(pal.accentAmber));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawEllipse(mapX(m_st.mark_x) - 4.0, mapY(m_st.mark_y) - 4.0, 8.0, 8.0);
            }
            gc->ResetClip();
            return;
        }

        // Otherwise draw crisp Symbol Definition Table + Engineering Tip (auto-wrapped, zero clipping)
        curY += 5.0;
        gc->SetPen(wxPen(pal.hairline, 1.0));
        gc->StrokeLine(x + 12.0, curY, x + w - 12.0, curY);
        curY += 8.0;

        const double tipReserveH = m_st.engineering_tip.empty() ? 10.0 : 38.0;
        const double descMaxW = std::max(80.0, w - 82.0);
        for (const auto& [sym, desc] : m_st.sym_defs)
        {
            if (curY > y + h - tipReserveH - 16.0) break;
            gc->SetBrush(wxBrush(pal.pillActiveBg));
            gc->SetPen(wxPen(pal.hairline, 1.0));
            gc->DrawRoundedRectangle(x + 12.0, curY - 2.0, 50.0, 18.0, 4.0);
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD), pal.accentBlue);
            DrawCenteredText(gc, sym, x + 37.0, curY + 7.0);

            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), pal.textPrimary);
            const double usedH = DrawWrappedText(gc, desc, x + 70.0, curY, descMaxW, 15.0, 2);
            curY += std::max(21.0, usedH + 5.0);
        }

        if (!m_st.engineering_tip.empty())
        {
            gc->SetFont(wxFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL), pal.accentAmber);
            DrawWrappedText(gc, "工程建议：" + m_st.engineering_tip, x + 12.0, y + h - 34.0, textMaxW, 15.0, 2);
        }
        gc->ResetClip();
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_mode);
        dc.SetBackground(wxBrush(pal.cardBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const wxSize sz = GetClientSize();
        const double W = static_cast<double>(sz.GetWidth());
        const double H = static_cast<double>(sz.GetHeight());
        if (W < 80.0 || H < 80.0) return;

        const double gap = 10.0;
        const double wL  = std::floor((W - gap) * 0.51);
        const double wR  = W - gap - wL;
        drawSchematicPanel(gc.get(), 0.0, 0.0, wL, H, pal);
        drawFormulaOrPlotPanel(gc.get(), wL + gap, 0.0, wR, H, pal);
    }

    LIXTEEN_THEME_MODE m_mode = LIXTEEN_THEME_MODE::DARK;
    CalcVisualState    m_st;
};

namespace
{

// ============================================================================
// Unit Multiplier Helpers
// ============================================================================
struct UnitOption { const char* label; double scale_to_base; };

const std::vector<UnitOption>& UnitOptionsFor(int kind)
{
    static const std::vector<UnitOption> kNone = {{"", 1.0}};
    static const std::vector<UnitOption> kRes  = {{"Ω", 1.0}, {"kΩ", 1e3}, {"MΩ", 1e6}};
    static const std::vector<UnitOption> kCap  = {{"pF", 1e-12}, {"nF", 1e-9}, {"μF", 1e-6}};
    static const std::vector<UnitOption> kInd  = {{"nH", 1e-9}, {"μH", 1e-6}, {"mH", 1e-3}};
    static const std::vector<UnitOption> kFreq = {{"Hz", 1.0}, {"kHz", 1e3}, {"MHz", 1e6}, {"GHz", 1e9}};
    static const std::vector<UnitOption> kTime = {{"ns", 1e-9}, {"μs", 1e-6}, {"ms", 1e-3}, {"s", 1.0}};
    static const std::vector<UnitOption> kLen  = {{"mm", 1.0}, {"mil", 0.0254}};
    switch (kind)
    {
    case 1: return kRes;
    case 2: return kCap;
    case 3: return kInd;
    case 4: return kFreq;
    case 5: return kTime;
    case 6: return kLen;
    default: return kNone;
    }
}

using lixteen::wb::StyleTextsRecursive;

}  // namespace

// ============================================================================
// LIXTEEN_CALCULATOR_DIALOG Implementation
// ============================================================================

LIXTEEN_CALCULATOR_DIALOG::LIXTEEN_CALCULATOR_DIALOG(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    const std::string&      aInitialToolId) :
    wxDialog(aParent,
             wxID_ANY,
             Wx("Lixteen 硬件工程计算器工作室"),
             wxDefaultPosition,
             wxSize(1240, 790),
             wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
    m_host(aHost),
    m_themeMode(aHost ? aHost->GetWorkbenchThemeMode() : LIXTEEN_THEME_MODE::DARK),
    m_dark(m_themeMode == LIXTEEN_THEME_MODE::DARK)
{
    SetMinSize(FromDIP(wxSize(1040, 680)));
    SetEscapeId(wxID_CANCEL);
    LixteenApplyAppWindowIcon(this);

    auto* root = new wxBoxSizer(wxHORIZONTAL);

    // ------------------------------------------------------------------------
    // Left Navigation Sidebar
    // ------------------------------------------------------------------------
    m_navCard = new MacCardPanel(this, 10);
    m_navCard->SetMinSize(FromDIP(wxSize(236, -1)));
    auto* navSizer = new wxBoxSizer(wxVERTICAL);

    auto* navTitle = new wxStaticText(m_navCard, wxID_ANY, Wx("工程拓扑目录 (14 项)"));
    wxFont ntf = navTitle->GetFont();
    ntf.SetWeight(wxFONTWEIGHT_BOLD);
    navTitle->SetFont(ntf);
    navSizer->Add(navTitle, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    m_searchCtrl = new wxTextCtrl(m_navCard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(-1, FromDIP(30)));
    m_searchCtrl->SetMinSize(wxSize(-1, FromDIP(30)));
    m_searchCtrl->SetHint(Wx("筛选：RC / 晶振 / 带通 / FB / mil"));
    m_searchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
        if (m_navPanel) m_navPanel->SetFilterQuery(Utf8(m_searchCtrl->GetValue()));
    });
    navSizer->Add(m_searchCtrl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    m_navPanel = new CalcNavPanel(m_navCard, [this](int idx) {
        if (idx >= 0 && idx < static_cast<int>(ToolCatalog().size()))
        {
            m_activeToolIdx = idx;
            m_solveModeIdx  = 0;
            m_variantIdx    = 0;
            rebuildToolUi(true);
        }
    });
    navSizer->Add(m_navPanel, 1, wxEXPAND | wxALL, FromDIP(4));
    m_navCard->SetSizer(navSizer);
    root->Add(m_navCard, 0, wxEXPAND | wxLEFT | wxTOP | wxBOTTOM, FromDIP(12));

    // ------------------------------------------------------------------------
    // Right Main Studio Column
    // ------------------------------------------------------------------------
    auto* rightCol = new wxBoxSizer(wxVERTICAL);

    // Header Row
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* hdrTextCol = new wxBoxSizer(wxVERTICAL);
    m_titleLbl = new wxStaticText(this, wxID_ANY, Wx("RC 充电与延迟时间"));
    LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    m_subLbl = new wxStaticText(this, wxID_ANY, wxEmptyString);
    hdrTextCol->Add(m_titleLbl, 0, wxBOTTOM, FromDIP(2));
    hdrTextCol->Add(m_subLbl, 0);
    hdrRow->Add(hdrTextCol, 1, wxALIGN_CENTER_VERTICAL);

    m_modeBadge = new MacStatusBadge(this, Wx("双向正反推理 · 实时求解"), MacBadgeTone::Accent, true);
    hdrRow->Add(m_modeBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
    rightCol->Add(hdrRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Inference Mode Selector Row + Optional Topology Variant Row
    m_modeBarPanel = new wxPanel(this, wxID_ANY);
    auto* modeRowSizer = new wxBoxSizer(wxHORIZONTAL);
    auto* modeTagLbl = new wxStaticText(m_modeBarPanel, wxID_ANY, Wx("求解方向:"));
    wxFont mtf = modeTagLbl->GetFont();
    mtf.SetWeight(wxFONTWEIGHT_BOLD);
    modeTagLbl->SetFont(mtf);
    modeRowSizer->Add(modeTagLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    for (int i = 0; i < 4; ++i)
    {
        auto* btn = new MacToolbarButton(m_modeBarPanel, wxID_ANY, wxEmptyString, MacIconId::None, MacButtonVariant::Capsule);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(28);
        btn->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent&) { SelectSolveMode(i); });
        m_modeBtns[static_cast<std::size_t>(i)] = btn;
        modeRowSizer->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    }
    m_modeBarPanel->SetSizer(modeRowSizer);
    rightCol->Add(m_modeBarPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_variantBarPanel = new wxPanel(this, wxID_ANY);
    auto* varRowSizer = new wxBoxSizer(wxHORIZONTAL);
    auto* varTagLbl = new wxStaticText(m_variantBarPanel, wxID_ANY, Wx("拓扑结构:"));
    varTagLbl->SetFont(mtf);
    varRowSizer->Add(varTagLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    for (int i = 0; i < 6; ++i)
    {
        auto* btn = new MacToolbarButton(m_variantBarPanel, wxID_ANY, wxEmptyString, MacIconId::None, MacButtonVariant::Ghost);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(26);
        btn->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent&) { SelectVariant(i); });
        m_variantBtns[static_cast<std::size_t>(i)] = btn;
        varRowSizer->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
    }
    m_variantBarPanel->SetSizer(varRowSizer);
    rightCol->Add(m_variantBarPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Upper Visual Topology + Formula/Live-Plot Card
    m_visualCard = new MacCardPanel(this, 10);
    auto* visSizer = new wxBoxSizer(wxVERTICAL);
    m_visualCanvas = new CalcVisualCanvas(m_visualCard);
    visSizer->Add(m_visualCanvas, 1, wxEXPAND | wxALL, FromDIP(10));
    m_visualCard->SetSizer(visSizer);
    rightCol->Add(m_visualCard, 1, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Lower Dual Cards (Inputs Left + Results Right)
    auto* lowerRow = new wxBoxSizer(wxHORIZONTAL);

    // Input Card
    m_inputCard = new MacCardPanel(this, 10);
    m_inputCard->SetMinSize(FromDIP(wxSize(420, 265)));
    auto* inSizer = new wxBoxSizer(wxVERTICAL);
    m_inputHdrLbl = new wxStaticText(m_inputCard, wxID_ANY, Wx("参数输入与快捷预设（修改任意值即时计算）"));
    m_inputHdrLbl->SetFont(mtf);
    inSizer->Add(m_inputHdrLbl, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(10));

    for (int i = 0; i < kMaxParams; ++i)
    {
        auto& rw = m_rows[static_cast<std::size_t>(i)];
        rw.rowPanel = new wxPanel(m_inputCard, wxID_ANY);
        auto* rs = new wxBoxSizer(wxHORIZONTAL);

        rw.symLbl = new wxStaticText(rw.rowPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(52), -1));
        rw.symLbl->SetFont(mtf);
        rw.nameLbl = new wxStaticText(rw.rowPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(124), -1));
        rw.editCtrl = new wxTextCtrl(rw.rowPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(116), FromDIP(29)));
        rw.editCtrl->SetMinSize(wxSize(FromDIP(116), FromDIP(29)));
        rw.unitBtn = new MacToolbarButton(rw.rowPanel, wxID_ANY, wxEmptyString, MacIconId::None, MacButtonVariant::Capsule);
        rw.unitBtn->SetUseParentBg(true);
        rw.unitBtn->SetMinHeightDip(29);
        rw.unitBtn->SetMinSize(FromDIP(wxSize(60, 29)));

        rw.editCtrl->Bind(wxEVT_TEXT, [this, i](wxCommandEvent&) {
            if (m_suppressEvents) return;
            auto& row = m_rows[static_cast<std::size_t>(i)];
            if (row.unitKind == UnitKind::Length)
            {
                // An empty or partial number is normal while replacing a selection.
                // Keep the last exact conversion available until editing is finished.
                const double value = readFieldBaseValue(i, std::numeric_limits<double>::quiet_NaN());
                if (row.baseValue && value == *row.baseValue)
                    row.editCtrl->SetToolTip(Wx(lixteen::units::LengthText(value, row.unitIdx == 1)
                                                + (row.unitIdx == 1 ? " mil" : " mm")));
                else
                    row.editCtrl->UnsetToolTip();
            }
            else
                row.baseValue.reset();
            m_lastUnitEditRow = i;
            recompute();
        });
        rw.editCtrl->Bind(wxEVT_KILL_FOCUS, [this, i](wxFocusEvent& event) {
            auto& row = m_rows[static_cast<std::size_t>(i)];
            if (row.unitKind == UnitKind::Length && row.baseValue
                && readFieldBaseValue(i, std::numeric_limits<double>::quiet_NaN()) != *row.baseValue)
                row.baseValue.reset();
            event.Skip();
        });
        rw.unitBtn->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent&) {
            cycleFieldUnit(i);
        });

        rs->Add(rw.symLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        rs->Add(rw.nameLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        rs->Add(rw.editCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        rs->Add(rw.unitBtn, 0, wxALIGN_CENTER_VERTICAL);
        rw.rowPanel->SetSizer(rs);
        inSizer->Add(rw.rowPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
    }

    m_presetRowPanel = new wxPanel(m_inputCard, wxID_ANY);
    auto* prSizer = new wxBoxSizer(wxHORIZONTAL);
    for (int i = 0; i < kMaxPresets; ++i)
    {
        auto* pb = new MacToolbarButton(m_presetRowPanel, wxID_ANY, wxEmptyString, MacIconId::None, MacButtonVariant::QuickChip);
        pb->SetUseParentBg(true);
        pb->SetMinHeightDip(25);
        pb->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent&) {
            if (i >= 0 && i < static_cast<int>(m_activePresets.size()) && m_activePresets[static_cast<std::size_t>(i)].apply)
            {
                // Selecting a mode may replace the entire preset vector during the callback.
                auto apply = m_activePresets[static_cast<std::size_t>(i)].apply;
                apply();
                recompute();
            }
        });
        m_presetBtns[static_cast<std::size_t>(i)] = pb;
        prSizer->Add(pb, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    }
    m_presetRowPanel->SetSizer(prSizer);
    inSizer->Add(m_presetRowPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(8));
    m_inputCard->SetSizer(inSizer);
    lowerRow->Add(m_inputCard, 5, wxEXPAND | wxRIGHT, FromDIP(10));

    // Result Card
    m_resultCard = new MacCardPanel(this, 10);
    m_resultCard->SetMinSize(FromDIP(wxSize(420, 265)));
    auto* resSizer = new wxBoxSizer(wxVERTICAL);
    m_resultHdrLbl = new wxStaticText(m_resultCard, wxID_ANY, Wx("求解结果与标准物料推荐"));
    m_resultHdrLbl->SetFont(mtf);
    resSizer->Add(m_resultHdrLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    m_heroValLbl = new wxStaticText(m_resultCard, wxID_ANY, Wx("--"));
    LixteenSetWindowFontRole(m_heroValLbl, LIXTEEN_FONT_ROLE::HERO_TITLE);
    resSizer->Add(m_heroValLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    m_heroSubLbl = new wxStaticText(m_resultCard, wxID_ANY, wxEmptyString);
    wxFont hsf = m_heroSubLbl->GetFont();
    hsf.SetWeight(wxFONTWEIGHT_SEMIBOLD);
    m_heroSubLbl->SetFont(hsf);
    resSizer->Add(m_heroSubLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    m_resultBodyLbl = new wxStaticText(m_resultCard, wxID_ANY, wxEmptyString);
    wxFont bf = m_resultBodyLbl->GetFont();
    bf.SetFamily(wxFONTFAMILY_TELETYPE);
    m_resultBodyLbl->SetFont(bf);
    resSizer->Add(m_resultBodyLbl, 1, wxEXPAND | wxALL, FromDIP(10));
    m_resultCard->SetSizer(resSizer);
    lowerRow->Add(m_resultCard, 5, wxEXPAND);

    rightCol->Add(lowerRow, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Footer Bar
    auto* ftrRow = new wxBoxSizer(wxHORIZONTAL);
    m_footerNoteLbl = new wxStaticText(this, wxID_ANY, Wx("点击输入框右侧单位胶囊可即时切换 Ω/kΩ、pF/nF/μF、mm/mil 等工程单位"));
    m_copyBtn = new MacToolbarButton(this, wxID_ANY, Wx("复制计算摘要"), MacIconId::DocumentSheet, MacButtonVariant::Capsule);
    m_copyBtn->SetUseParentBg(true);
    m_copyBtn->SetMinHeightDip(32);
    m_copyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { copySummaryToClipboard(); });

    m_closeBtn = new MacToolbarButton(this, wxID_ANY, Wx("关闭"), MacIconId::None, MacButtonVariant::PrimaryAccent);
    m_closeBtn->SetUseParentBg(true);
    m_closeBtn->SetMinHeightDip(32);
    m_closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });

    ftrRow->Add(m_footerNoteLbl, 1, wxALIGN_CENTER_VERTICAL);
    ftrRow->Add(m_copyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    ftrRow->Add(m_closeBtn, 0, wxALIGN_CENTER_VERTICAL);
    rightCol->Add(ftrRow, 0, wxEXPAND);

    root->Add(rightCol, 1, wxEXPAND | wxALL, FromDIP(12));
    SetSizer(root);

    SelectToolById(aInitialToolId);
    ApplyThemeMode(m_themeMode);
    Layout();
    CentreOnParent();
}

void LIXTEEN_CALCULATOR_DIALOG::ApplyTheme(bool aDark)
{
    ApplyThemeMode(aDark ? LIXTEEN_THEME_MODE::DARK : LIXTEEN_THEME_MODE::LIGHT);
}

void LIXTEEN_CALCULATOR_DIALOG::ApplyThemeMode(LIXTEEN_THEME_MODE aMode)
{
    m_themeMode = aMode;
    m_dark      = (aMode == LIXTEEN_THEME_MODE::DARK);
    const MacThemePalette pal = GetMacPalette(aMode);

    SetBackgroundColour(pal.surfaceBg);
    SetForegroundColour(pal.textPrimary);
    if (m_modeBarPanel) m_modeBarPanel->SetBackgroundColour(pal.surfaceBg);
    if (m_variantBarPanel) m_variantBarPanel->SetBackgroundColour(pal.surfaceBg);

    m_navCard->SetCardColours(pal.cardBg, pal.hairline);
    m_visualCard->SetCardColours(pal.cardBg, pal.hairline);
    m_inputCard->SetCardColours(pal.cardBg, pal.hairline);
    m_resultCard->SetCardColours(pal.cardBg, pal.hairline);

    m_navCard->SetBackgroundColour(pal.cardBg);
    m_inputCard->SetBackgroundColour(pal.cardBg);
    m_resultCard->SetBackgroundColour(pal.cardBg);
    if (m_presetRowPanel) m_presetRowPanel->SetBackgroundColour(pal.cardBg);
    for (auto& rw : m_rows)
    {
        if (rw.rowPanel) rw.rowPanel->SetBackgroundColour(pal.cardBg);
    }

    StyleTextsRecursive(this, pal);
    m_subLbl->SetForegroundColour(pal.textSecondary);
    m_footerNoteLbl->SetForegroundColour(pal.textSecondary);
    m_heroValLbl->SetForegroundColour(pal.accentBlue);
    m_heroSubLbl->SetForegroundColour(pal.accentTeal);

    for (auto& rw : m_rows)
    {
        if (rw.symLbl) rw.symLbl->SetForegroundColour(rw.isTarget ? pal.accentTeal : pal.accentBlue);
        if (rw.editCtrl && rw.isTarget)
        {
            rw.editCtrl->SetBackgroundColour(pal.pillActiveBg);
            rw.editCtrl->SetForegroundColour(pal.accentTeal);
        }
        if (rw.unitBtn) rw.unitBtn->ApplyTheme(m_dark);
    }

    if (m_navPanel) m_navPanel->SetThemeMode(aMode);
    if (m_visualCanvas) m_visualCanvas->SetThemeMode(aMode);
    if (m_modeBadge)
    {
        m_modeBadge->SetBackgroundColour(pal.surfaceBg);
        m_modeBadge->ApplyTheme(m_dark);
    }
    for (auto* b : m_modeBtns) if (b) b->ApplyTheme(m_dark);
    for (auto* b : m_variantBtns) if (b) b->ApplyTheme(m_dark);
    for (auto* b : m_presetBtns) if (b) b->ApplyTheme(m_dark);
    if (m_copyBtn) m_copyBtn->ApplyTheme(m_dark);
    if (m_closeBtn) m_closeBtn->ApplyTheme(m_dark);

    ApplyMacWindowTitlebarTheme(this, m_dark);
    SyncWindowSubtreeExplorerTheme(this, m_dark);
    Refresh(true);
}

std::string LIXTEEN_CALCULATOR_DIALOG::ActiveToolId() const
{
    const auto& items = ToolCatalog();
    if (m_activeToolIdx >= 0 && m_activeToolIdx < static_cast<int>(items.size()))
        return items[static_cast<std::size_t>(m_activeToolIdx)].id;
    return "rc_delay";
}

void LIXTEEN_CALCULATOR_DIALOG::SelectToolById(const std::string& aToolId)
{
    const auto& items = ToolCatalog();
    int found = 0;
    for (int i = 0; i < static_cast<int>(items.size()); ++i)
    {
        if (items[static_cast<std::size_t>(i)].id == aToolId) { found = i; break; }
    }
    m_activeToolIdx = found;
    m_solveModeIdx  = 0;
    m_variantIdx    = 0;
    if (m_navPanel) m_navPanel->SetSelectedToolIndex(found);
    rebuildToolUi(true);
}

void LIXTEEN_CALCULATOR_DIALOG::SelectSolveMode(int aModeIdx)
{
    if (aModeIdx < 0 || aModeIdx >= m_activeModeCount) return;
    const bool newCapTarget = ActiveToolId() == "parallel_capacitor"
                              && m_solveModeIdx != aModeIdx && aModeIdx != 0;
    m_solveModeIdx = aModeIdx;
    if (newCapTarget)
        m_rows[2].parameter.clear(); // Ceq has different parallel and series defaults.
    rebuildToolUi(false);
}

void LIXTEEN_CALCULATOR_DIALOG::SelectVariant(int aVariantIdx)
{
    if (aVariantIdx < 0 || aVariantIdx >= m_activeVariantCount) return;
    const int prevVar = m_variantIdx;
    m_variantIdx = aVariantIdx;
    if (ActiveToolId() == "dcdc_inductor_ripple" && prevVar != aVariantIdx)
    {
        // Switch the unedited stock example only. Keep a custom voltage pair for validation.
        if (readFieldBaseValue(0, -1) == (prevVar == 0 ? 12.0 : 5.0)
            && readFieldBaseValue(1, -1) == (prevVar == 0 ? 3.3 : 12.0))
        {
            setFieldBaseValue(0, aVariantIdx == 0 ? 12.0 : 5.0);
            setFieldBaseValue(1, aVariantIdx == 0 ? 3.3 : 12.0);
        }
    }
    if (ActiveToolId() == "pcb_impedance")
    {
        const bool wasDiff = (prevVar >= 3);
        const bool nowDiff = (aVariantIdx >= 3);
        if (wasDiff != nowDiff)
        {
            const double curZ = readFieldBaseValue(0, 50.0);
            if (nowDiff && std::abs(curZ - 50.0) < 1.0)
                setFieldBaseValue(0, 90.0);
            else if (!nowDiff && (std::abs(curZ - 90.0) < 1.0 || std::abs(curZ - 100.0) < 1.0))
                setFieldBaseValue(0, 50.0);
        }
    }
    rebuildToolUi(false);
}

void LIXTEEN_CALCULATOR_DIALOG::configureRow(int aIdx, const ParamFieldDef& aDef, bool aResetValue)
{
    if (aIdx < 0 || aIdx >= kMaxParams) return;
    auto& rw = m_rows[static_cast<std::size_t>(aIdx)];
    // A row slot is reused across many tools (e.g. R3 -> Req, Vf -> VOL, mm -> dBm).
    // Preserve inputs across solve directions only while their physical meaning stays the same.
    const bool sameParameter = rw.parameter == aDef.symbol
                               && rw.unitKind == aDef.unit_kind && rw.fixedUnit == aDef.fixed_unit;
    const bool impedanceTarget = ActiveToolId() == "pcb_impedance" && aIdx == 0;
    rw.parameter = aDef.symbol;
    aResetValue = aResetValue || (!sameParameter && !impedanceTarget);
    rw.rowPanel->Show(true);
    rw.symLbl->SetLabel(Wx(aDef.symbol));
    rw.nameLbl->SetLabel(Wx(aDef.label));
    rw.isTarget = aDef.is_target;
    rw.editCtrl->SetEditable(!aDef.is_target);

    if (aResetValue)
    {
        rw.baseValue.reset();
        rw.unitSelected = false;
        rw.editCtrl->UnsetToolTip();
        rw.unitKind  = aDef.unit_kind;
        rw.unitIdx   = aDef.default_unit_idx;
        rw.fixedUnit = aDef.fixed_unit;
    }

    if (rw.unitKind == UnitKind::None)
    {
        rw.unitBtn->SetLabel(Wx(rw.fixedUnit));
        rw.unitBtn->Enable(false);
    }
    else
    {
        const auto& opts = UnitOptionsFor(static_cast<int>(rw.unitKind));
        rw.unitIdx = std::clamp(rw.unitIdx, 0, static_cast<int>(opts.size()) - 1);
        rw.unitBtn->SetLabel(Wx(opts[static_cast<std::size_t>(rw.unitIdx)].label));
        rw.unitBtn->Enable(true);
    }

    if (aResetValue)
    {
        m_suppressEvents = true;
        rw.editCtrl->ChangeValue(Wx(FmtNum(aDef.default_display_val, 4)));
        m_suppressEvents = false;
    }
    rw.rowPanel->Layout();
}

void LIXTEEN_CALCULATOR_DIALOG::hideUnusedRows(int aUsedCount)
{
    for (int i = aUsedCount; i < kMaxParams; ++i)
        m_rows[static_cast<std::size_t>(i)].rowPanel->Show(false);
}

void LIXTEEN_CALCULATOR_DIALOG::configurePresets(const std::vector<PresetDef>& aPresets)
{
    m_activePresets = aPresets;
    const bool any = !aPresets.empty();
    m_presetRowPanel->Show(any);
    for (int i = 0; i < kMaxPresets; ++i)
    {
        auto* b = m_presetBtns[static_cast<std::size_t>(i)];
        if (i < static_cast<int>(aPresets.size()))
        {
            b->SetLabel(Wx(aPresets[static_cast<std::size_t>(i)].label));
            b->SetSemanticTint(MacSemanticTint::Blue);
            b->Show(true);
        }
        else
        {
            b->Show(false);
        }
    }
    m_presetRowPanel->Layout();
}

void LIXTEEN_CALCULATOR_DIALOG::cycleFieldUnit(int aIdx)
{
    if (aIdx < 0 || aIdx >= kMaxParams) return;
    auto& rw = m_rows[static_cast<std::size_t>(aIdx)];
    if (rw.unitKind == UnitKind::None) return;
    const auto& opts = UnitOptionsFor(static_cast<int>(rw.unitKind));
    if (opts.size() < 2) return;

    const double baseVal = readFieldBaseValue(aIdx, std::numeric_limits<double>::quiet_NaN());
    rw.unitIdx = (rw.unitIdx + 1) % static_cast<int>(opts.size());
    rw.unitSelected = true;
    rw.unitBtn->SetLabel(Wx(opts[static_cast<std::size_t>(rw.unitIdx)].label));
    if (std::isfinite(baseVal))
        setFieldBaseValue(aIdx, baseVal);
    else
        rw.baseValue.reset();
    rw.rowPanel->Layout();
    recompute();
}

double LIXTEEN_CALCULATOR_DIALOG::readFieldBaseValue(int aIdx, double aFallback) const
{
    if (aIdx < 0 || aIdx >= kMaxParams) return aFallback;
    const auto& rw = m_rows[static_cast<std::size_t>(aIdx)];
    if (rw.baseValue && rw.unitKind != UnitKind::Length)
        return *rw.baseValue;
    double v = aFallback;
    if (!rw.editCtrl->GetValue().ToCDouble(&v)) return aFallback;
    if (rw.unitKind == UnitKind::None) return v;
    const auto& opts = UnitOptionsFor(static_cast<int>(rw.unitKind));
    const int ui = std::clamp(rw.unitIdx, 0, static_cast<int>(opts.size()) - 1);
    const double scale = opts[static_cast<std::size_t>(ui)].scale_to_base;
    if (rw.baseValue)
    {
        const double mm = *rw.baseValue;
        double shown = 0.0;
        if (Wx(LengthFieldText(mm, mm / scale, ui == 1)).ToCDouble(&shown) && v == shown)
            return mm;
    }
    return v * scale;
}

void LIXTEEN_CALCULATOR_DIALOG::setFieldBaseValue(int aIdx, double aBaseVal)
{
    if (aIdx < 0 || aIdx >= kMaxParams || !std::isfinite(aBaseVal)) return;
    auto& rw = m_rows[static_cast<std::size_t>(aIdx)];
    rw.baseValue = aBaseVal;
    double disp = aBaseVal;
    if (rw.unitKind != UnitKind::None)
    {
        const auto& opts = UnitOptionsFor(static_cast<int>(rw.unitKind));
        // Auto-select cleanest unit when writing a reverse-solved output target
        if (rw.isTarget && !rw.unitSelected && rw.unitKind != UnitKind::Length && aBaseVal > 0.0)
        {
            int bestIdx = rw.unitIdx;
            for (int k = 0; k < static_cast<int>(opts.size()); ++k)
            {
                const double d = aBaseVal / opts[static_cast<std::size_t>(k)].scale_to_base;
                if (d >= 0.8 && d < 999.0) { bestIdx = k; break; }
            }
            rw.unitIdx = bestIdx;
            rw.unitBtn->SetLabel(Wx(opts[static_cast<std::size_t>(bestIdx)].label));
        }
        disp = aBaseVal / opts[static_cast<std::size_t>(rw.unitIdx)].scale_to_base;
    }
    m_suppressEvents = true;
    if (rw.unitKind == UnitKind::Length)
    {
        const auto exact = lixteen::units::LengthText(aBaseVal, rw.unitIdx == 1);
        rw.editCtrl->ChangeValue(Wx(LengthFieldText(aBaseVal, disp, rw.unitIdx == 1)));
        rw.editCtrl->SetToolTip(Wx(exact + (rw.unitIdx == 1 ? " mil" : " mm")));
    }
    else
        rw.editCtrl->ChangeValue(Wx(FieldNumber(disp)));
    m_suppressEvents = false;
}

std::string LIXTEEN_CALCULATOR_DIALOG::formatFieldDisplay(int aIdx) const
{
    if (aIdx < 0 || aIdx >= kMaxParams) return "";
    const auto& rw = m_rows[static_cast<std::size_t>(aIdx)];
    const std::string txt = Utf8(rw.editCtrl->GetValue());
    const std::string unit = (rw.unitKind == UnitKind::None)
                                 ? rw.fixedUnit
                                 : std::string(UnitOptionsFor(static_cast<int>(rw.unitKind))[static_cast<std::size_t>(rw.unitIdx)].label);
    return unit.empty() ? txt : (txt + " " + unit);
}

void LIXTEEN_CALCULATOR_DIALOG::loadProjectStackupIntoImpedance()
{
    if (!m_host) return;
    lixteen::sim::SimBoardSnapshot snap;
    std::string err;
    if (!m_host->BuildLiveSimBoardSnapshot(snap, err) || snap.stackup.dielectrics.empty())
        return;
    const auto& d0 = snap.stackup.dielectrics.front();
    const double tCu = snap.stackup.copper_layers.empty() ? 0.035 : snap.stackup.copper_layers.front().thickness_mm;
    setFieldBaseValue(2, d0.thickness_mm);
    setFieldBaseValue(3, d0.epsilon_r);
    setFieldBaseValue(4, tCu);
}

void LIXTEEN_CALCULATOR_DIALOG::rebuildToolUi(bool aResetDefaults)
{
    const auto& item = ToolCatalog()[static_cast<std::size_t>(m_activeToolIdx)];
    m_titleLbl->SetLabel(Wx(item.name));
    m_subLbl->SetLabel(Wx(item.subtitle));
    const std::string& id = item.id;

    auto setModes = [&](const std::vector<std::string>& labels)
    {
        m_activeModeCount = static_cast<int>(labels.size());
        m_solveModeIdx    = std::clamp(m_solveModeIdx, 0, std::max(0, m_activeModeCount - 1));
        m_modeBarPanel->Show(m_activeModeCount > 1);
        for (int i = 0; i < 4; ++i)
        {
            auto* b = m_modeBtns[static_cast<std::size_t>(i)];
            if (i < m_activeModeCount)
            {
                b->SetLabel(Wx(labels[static_cast<std::size_t>(i)]));
                b->SetVariant(i == m_solveModeIdx ? MacButtonVariant::PrimaryAccent : MacButtonVariant::Capsule);
                b->SetActive(i == m_solveModeIdx);
                b->Show(true);
            }
            else b->Show(false);
        }
        m_modeBarPanel->Layout();
    };

    auto setVariants = [&](const std::vector<std::string>& labels)
    {
        m_activeVariantCount = static_cast<int>(labels.size());
        m_variantIdx         = std::clamp(m_variantIdx, 0, std::max(0, m_activeVariantCount - 1));
        m_variantBarPanel->Show(m_activeVariantCount > 0);
        for (int i = 0; i < 6; ++i)
        {
            auto* b = m_variantBtns[static_cast<std::size_t>(i)];
            if (i < m_activeVariantCount)
            {
                b->SetLabel(Wx(labels[static_cast<std::size_t>(i)]));
                b->SetVariant(i == m_variantIdx ? MacButtonVariant::Capsule : MacButtonVariant::Ghost);
                b->SetActive(i == m_variantIdx);
                b->Show(true);
            }
            else b->Show(false);
        }
        m_variantBarPanel->Layout();
    };

    if (id == "rc_delay")
    {
        setModes({"正推：求延迟时间 t", "反推：由目标时间求 R", "反推：由目标时间求 C"});
        setVariants({});
        configureRow(0, {"R",   "串联电阻",   UnitKind::Resistance,  "", 1, 10.0,  m_solveModeIdx == 1}, aResetDefaults);
        configureRow(1, {"C",   "充电电容",   UnitKind::Capacitance, "", 1, 100.0, m_solveModeIdx == 2}, aResetDefaults);
        configureRow(2, {"Vin", "输入阶跃电压", UnitKind::None,       "V", 0, 3.3,  false}, aResetDefaults);
        configureRow(3, {"Vth", "触发阈值电压", UnitKind::None,       "V", 0, 2.0,  false}, aResetDefaults);
        configureRow(4, {"t",   "目标延迟时间", UnitKind::Time,       "", 2, 1.0,  m_solveModeIdx == 0}, aResetDefaults);
        hideUnusedRows(5);
        configurePresets({
            {"MCU 复位 10ms", [this]() { setFieldBaseValue(0, 10e3); setFieldBaseValue(1, 1e-6); setFieldBaseValue(2, 3.3); setFieldBaseValue(3, 2.0); setFieldBaseValue(4, 10e-3); }},
            {"按键消抖 20ms", [this]() { setFieldBaseValue(0, 20e3); setFieldBaseValue(1, 1e-6); setFieldBaseValue(2, 3.3); setFieldBaseValue(3, 2.1); setFieldBaseValue(4, 20e-3); }},
            {"软启动 1ms",    [this]() { setFieldBaseValue(0, 10e3); setFieldBaseValue(1, 100e-9); setFieldBaseValue(2, 5.0); setFieldBaseValue(3, 3.16); setFieldBaseValue(4, 1e-3); }},
        });
    }
    else if (id == "crystal_load_cap")
    {
        setModes({"反推：由目标 CL 求匹配电容 C1/C2", "正推：由 C1/C2 求有效 CL"});
        setVariants({});
        configureRow(0, {"CL",     "晶振标称负载 CL", UnitKind::None, "pF",  0, 12.0, m_solveModeIdx == 1}, aResetDefaults);
        configureRow(1, {"C1",     "外部负载电容 C1", UnitKind::None, "pF",  0, 18.0, m_solveModeIdx == 0}, aResetDefaults);
        configureRow(2, {"C2",     "外部负载电容 C2", UnitKind::None, "pF",  0, 18.0, m_solveModeIdx == 0}, aResetDefaults);
        configureRow(3, {"Cstray", "PCB 寄生电容",   UnitKind::None, "pF",  0, 3.0,  false}, aResetDefaults);
        configureRow(4, {"f",      "晶振频率",       UnitKind::None, "MHz", 0, 16.0, false}, aResetDefaults);
        configureRow(5, {"ESR",    "晶振等效串联电阻", UnitKind::None, "Ω",   0, 60.0, false}, aResetDefaults);
        configurePresets({
            {"8MHz / 18pF",   [this]() { SelectSolveMode(0); setFieldBaseValue(0, 18.0); setFieldBaseValue(3, 3.0); setFieldBaseValue(4, 8.0); setFieldBaseValue(5, 80.0); }},
            {"16MHz / 12pF",  [this]() { SelectSolveMode(0); setFieldBaseValue(0, 12.0); setFieldBaseValue(3, 3.0); setFieldBaseValue(4, 16.0); setFieldBaseValue(5, 60.0); }},
            {"25MHz / 10pF",  [this]() { SelectSolveMode(0); setFieldBaseValue(0, 10.0); setFieldBaseValue(3, 2.5); setFieldBaseValue(4, 25.0); setFieldBaseValue(5, 50.0); }},
            {"32.768k/12.5p", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 12.5); setFieldBaseValue(3, 3.0); setFieldBaseValue(4, 0.032768); setFieldBaseValue(5, 50000.0); }},
        });
    }
    else if (id == "resistor_divider")
    {
        setModes({"正推：求 Vout", "反推：求 R1", "反推：求 R2", "自动最优 E96 配对"});
        setVariants({});
        configureRow(0, {"Vin",  "输入电压",     UnitKind::None,       "V", 0, 12.0, false}, aResetDefaults);
        configureRow(1, {"Vout", "输出/目标电压", UnitKind::None,       "V", 0, 3.3,  m_solveModeIdx == 0}, aResetDefaults);
        configureRow(2, {"R1",   "上偏电阻 R1",  UnitKind::Resistance, "",  1, 27.0, m_solveModeIdx == 1 || m_solveModeIdx == 3}, aResetDefaults);
        configureRow(3, {"R2",   "下偏电阻 R2",  UnitKind::Resistance, "",  1, 10.0, m_solveModeIdx == 2 || m_solveModeIdx == 3}, aResetDefaults);
        configureRow(4, {"RL",   "负载电阻(0=开路)", UnitKind::Resistance, "", 1, 0.0, false}, aResetDefaults);
        hideUnusedRows(5);
        configurePresets({
            {"12V → 3.3V ADC", [this]() { SelectSolveMode(1); setFieldBaseValue(0, 12.0); setFieldBaseValue(1, 3.3); setFieldBaseValue(3, 10e3); setFieldBaseValue(4, 0.0); }},
            {"24V → 3.0V ADC", [this]() { SelectSolveMode(1); setFieldBaseValue(0, 24.0); setFieldBaseValue(1, 3.0); setFieldBaseValue(3, 10e3); setFieldBaseValue(4, 0.0); }},
            {"5V → 3.3V 电平", [this]() { SelectSolveMode(1); setFieldBaseValue(0, 5.0);  setFieldBaseValue(1, 3.3); setFieldBaseValue(3, 10e3); setFieldBaseValue(4, 0.0); }},
        });
    }
    else if (id == "parallel_resistor")
    {
        setModes({"正推：求等效并联 Req", "反推：由目标 Req 求补并 R2"});
        setVariants(m_solveModeIdx == 0 ? std::vector<std::string>{"2 颗并联", "3 颗并联", "4 颗并联"} : std::vector<std::string>{});
        configureRow(0, {"R1",  "支路电阻 R1", UnitKind::Resistance, "", 1, 10.0, false}, aResetDefaults);
        configureRow(1, {"R2",  "支路/补并 R2", UnitKind::Resistance, "", 1, 10.0, m_solveModeIdx == 1}, aResetDefaults);
        if (m_solveModeIdx == 0)
        {
            configureRow(2, {"R3", "支路电阻 R3(选填)", UnitKind::Resistance, "", 1, 10.0, false}, aResetDefaults);
            configureRow(3, {"R4", "支路电阻 R4(选填)", UnitKind::Resistance, "", 1, 10.0, false}, aResetDefaults);
            m_rows[2].rowPanel->Show(m_variantIdx >= 1);
            m_rows[3].rowPanel->Show(m_variantIdx >= 2);
            configureRow(4, {"V",  "外加电压(算功耗)", UnitKind::None, "V", 0, 5.0, false}, aResetDefaults);
            hideUnusedRows(5);
        }
        else
        {
            configureRow(2, {"Req", "目标并联阻值", UnitKind::Resistance, "", 1, 3.3, false}, aResetDefaults);
            configureRow(3, {"V",   "外加电压(算功耗)", UnitKind::None, "V", 0, 5.0, false}, aResetDefaults);
            hideUnusedRows(4);
        }
        configurePresets({
            {"10k || 10k", [this]() { SelectSolveMode(0); SelectVariant(0); setFieldBaseValue(0, 10e3); setFieldBaseValue(1, 10e3); }},
            {"10k 补并成 3.3k", [this]() { SelectSolveMode(1); setFieldBaseValue(0, 10e3); setFieldBaseValue(2, 3.3e3); }},
        });
    }
    else if (id == "parallel_capacitor")
    {
        setModes({"正推：同时算并联与串联", "反推：并联补容 C2", "反推：串联降容 C2"});
        setVariants({});
        configureRow(0, {"C1",   "现有电容 C1",   UnitKind::Capacitance, "", 1, 100.0, false}, aResetDefaults);
        configureRow(1, {"C2",   "第二/求解电容", UnitKind::Capacitance, "", 1, 100.0, m_solveModeIdx != 0}, aResetDefaults);
        if (m_solveModeIdx == 0)
        {
            configureRow(2, {"C3", "第三电容(选填)", UnitKind::Capacitance, "", 1, 0.0, false}, aResetDefaults);
            configureRow(3, {"C4", "第四电容(选填)", UnitKind::Capacitance, "", 1, 0.0, false}, aResetDefaults);
            hideUnusedRows(4);
        }
        else
        {
            configureRow(2, {"Ceq", "目标总容值", UnitKind::Capacitance, "", 1, m_solveModeIdx == 1 ? 150.0 : 47.0, false}, aResetDefaults);
            hideUnusedRows(3);
        }
        configurePresets({
            {"100nF + 100nF", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 100e-9); setFieldBaseValue(1, 100e-9); setFieldBaseValue(2, 0); setFieldBaseValue(3, 0); }},
            {"22pF 串联成 12pF", [this]() { SelectSolveMode(2); setFieldBaseValue(0, 22e-12); setFieldBaseValue(2, 12e-12); }},
        });
    }
    else if (id == "led_i2c_resistor")
    {
        setModes({"LED：反推限流电阻 R", "LED：正推电流 If", "I2C 总线上拉阻值区间"});
        setVariants({});
        if (m_solveModeIdx < 2)
        {
            configureRow(0, {"Vs", "电源电压", UnitKind::None, "V",  0, 3.3,  false}, aResetDefaults);
            configureRow(1, {"Vf", "LED 压降", UnitKind::None, "V",  0, 2.0,  false}, aResetDefaults);
            configureRow(2, {"If", "工作电流", UnitKind::None, "mA", 0, 10.0, m_solveModeIdx == 1}, aResetDefaults);
            configureRow(3, {"R",  "限流电阻", UnitKind::Resistance, "", 0, 130.0, m_solveModeIdx == 0}, aResetDefaults);
            hideUnusedRows(4);
            configurePresets({
                {"3.3V 红灯 5mA", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 3.3); setFieldBaseValue(1, 1.9); setFieldBaseValue(2, 5.0); }},
                {"5V 绿/蓝灯 10mA", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 5.0); setFieldBaseValue(1, 3.0); setFieldBaseValue(2, 10.0); }},
            });
        }
        else
        {
            configureRow(0, {"VDD",  "总线供电电压", UnitKind::None, "V",  0, 3.3,   false}, aResetDefaults);
            configureRow(1, {"VOL",  "低电平上限",   UnitKind::None, "V",  0, 0.4,   false}, aResetDefaults);
            configureRow(2, {"IOL",  "灌电流能力",   UnitKind::None, "mA", 0, 3.0,   false}, aResetDefaults);
            configureRow(3, {"Cbus", "总线电容",     UnitKind::None, "pF", 0, 100.0, false}, aResetDefaults);
            configureRow(4, {"tr",   "允许上升沿",   UnitKind::None, "ns", 0, 300.0, false}, aResetDefaults);
            hideUnusedRows(5);
            configurePresets({
                {"100kHz 标准模式", [this]() { setFieldBaseValue(0, 3.3); setFieldBaseValue(3, 150.0); setFieldBaseValue(4, 1000.0); }},
                {"400kHz 快速模式", [this]() { setFieldBaseValue(0, 3.3); setFieldBaseValue(3, 100.0); setFieldBaseValue(4, 300.0); }},
                {"1MHz Fm+ 模式",   [this]() { setFieldBaseValue(0, 3.3); setFieldBaseValue(2, 20.0); setFieldBaseValue(3, 120.0); setFieldBaseValue(4, 120.0); }},
            });
        }
    }
    else if (id == "lc_resonance")
    {
        setModes({"正推：求谐振频率 f0", "反推：由 f0 和 C 求 L", "反推：由 f0 和 L 求 C"});
        setVariants({});
        configureRow(0, {"L",  "电感值 L",     UnitKind::Inductance,  "", 1, 10.0,  m_solveModeIdx == 1}, aResetDefaults);
        configureRow(1, {"C",  "电容值 C",     UnitKind::Capacitance, "", 1, 100.0, m_solveModeIdx == 2}, aResetDefaults);
        configureRow(2, {"f0", "谐振频率 f0",  UnitKind::Frequency,   "", 1, 159.15, m_solveModeIdx == 0}, aResetDefaults);
        configureRow(3, {"Rs", "等效串联电阻", UnitKind::Resistance,  "", 0, 1.0,   false}, aResetDefaults);
        hideUnusedRows(4);
        configurePresets({
            {"13.56MHz NFC",  [this]() { SelectSolveMode(2); setFieldBaseValue(0, 1.2e-6); setFieldBaseValue(2, 13.56e6); }},
            {"2.45GHz RF",    [this]() { SelectSolveMode(2); setFieldBaseValue(0, 2.2e-9); setFieldBaseValue(2, 2.45e9); }},
            {"100kHz 电源滤波", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 10e-6); setFieldBaseValue(1, 253e-9); }},
        });
    }
    else if (id == "rc_rl_filter")
    {
        setModes({"正推：求截止频率 fc", "反推：由 fc 求电阻 R", "反推：由 fc 求 C / L"});
        setVariants({"RC 低通 (LPF)", "RC 高通 (HPF)", "RL 低通 (LPF)", "RL 高通 (HPF)"});
        const bool isRc = (m_variantIdx < 2);
        configureRow(0, {"R",     "电阻 R",       UnitKind::Resistance, "", 1, 1.0,  m_solveModeIdx == 1}, aResetDefaults);
        if (isRc)
            configureRow(1, {"C", "电容 C",       UnitKind::Capacitance, "", 1, 100.0, m_solveModeIdx == 2}, aResetDefaults);
        else
            configureRow(1, {"L", "电感 L",       UnitKind::Inductance,  "", 1, 10.0,  m_solveModeIdx == 2}, aResetDefaults);
        configureRow(2, {"fc",    "截止频率(-3dB)", UnitKind::Frequency, "", 1, 1.5915, m_solveModeIdx == 0}, aResetDefaults);
        configureRow(3, {"ftest", "测试评估频点",   UnitKind::Frequency, "", 1, 10.0,   false}, aResetDefaults);
        hideUnusedRows(4);
        configurePresets({
            {"音频 20kHz",     [this]() { SelectVariant(0); SelectSolveMode(1); setFieldBaseValue(1, 10e-9); setFieldBaseValue(2, 20e3); setFieldBaseValue(3, 100e3); }},
            {"ADC 抗混叠 10kHz", [this]() { SelectVariant(0); SelectSolveMode(2); setFieldBaseValue(0, 1.6e3); setFieldBaseValue(2, 10e3); setFieldBaseValue(3, 100e3); }},
            {"隔直高通 20Hz",  [this]() { SelectVariant(1); SelectSolveMode(2); setFieldBaseValue(0, 10e3); setFieldBaseValue(2, 20.0); setFieldBaseValue(3, 1e3); }},
        });
    }
    else if (id == "pi_bandpass_filter")
    {
        setModes({"反推综合：由 f0/BW/Z0 求 6 元件", "正推分析：由 6 元件算 ABCD 频响"});
        setVariants(m_solveModeIdx == 0 ? std::vector<std::string>{"Butterworth 平坦", "Chebyshev 0.1dB", "Chebyshev 0.5dB"} : std::vector<std::string>{});
        if (m_solveModeIdx == 0)
        {
            configureRow(0, {"f0", "中心频率 f0",  UnitKind::Frequency, "", 2, 100.0, false}, aResetDefaults);
            configureRow(1, {"BW", "-3dB 通带宽度", UnitKind::Frequency, "", 2, 20.0,  false}, aResetDefaults);
            configureRow(2, {"Z0", "系统特征阻抗",  UnitKind::None,      "Ω", 0, 50.0, false}, aResetDefaults);
            hideUnusedRows(3);
            configurePresets({
                {"FM 100MHz ±10M",   [this]() { setFieldBaseValue(0, 100e6); setFieldBaseValue(1, 20e6); setFieldBaseValue(2, 50.0); }},
                {"433MHz ISM ±15M",  [this]() { setFieldBaseValue(0, 433.92e6); setFieldBaseValue(1, 30e6); setFieldBaseValue(2, 50.0); }},
                {"2.45GHz WiFi ±50M", [this]() { setFieldBaseValue(0, 2.45e9); setFieldBaseValue(1, 100e6); setFieldBaseValue(2, 50.0); }},
            });
        }
        else
        {
            configureRow(0, {"Cp1", "左并联电容 Cp1", UnitKind::Capacitance, "", 0, 159.15, false}, aResetDefaults);
            configureRow(1, {"Lp1", "左并联电感 Lp1", UnitKind::Inductance,  "", 0, 15.92,  false}, aResetDefaults);
            configureRow(2, {"Ls",  "中串联电感 Ls",  UnitKind::Inductance,  "", 0, 795.77, false}, aResetDefaults);
            configureRow(3, {"Cs",  "中串联电容 Cs",  UnitKind::Capacitance, "", 0, 3.183,  false}, aResetDefaults);
            configureRow(4, {"Cp2", "右并联电容 Cp2", UnitKind::Capacitance, "", 0, 159.15, false}, aResetDefaults);
            configureRow(5, {"Lp2", "右并联电感 Lp2", UnitKind::Inductance,  "", 0, 15.92,  false}, aResetDefaults);
            configurePresets({
                {"载入 100MHz 示例", [this]() {
                    setFieldBaseValue(0, 159.15e-12); setFieldBaseValue(1, 15.915e-9);
                    setFieldBaseValue(2, 795.77e-9);  setFieldBaseValue(3, 3.183e-12);
                    setFieldBaseValue(4, 159.15e-12); setFieldBaseValue(5, 15.915e-9);
                }},
            });
        }
    }
    else if (id == "dcdc_fb_divider")
    {
        setModes({"反推 Rtop", "正推 Vout", "反推 Rbot", "自动最优 E96 配对"});
        setVariants({});
        configureRow(0, {"Vfb",  "芯片反馈基准 Vfb", UnitKind::None,       "V",  0, 0.80,  false}, aResetDefaults);
        configureRow(1, {"Vout", "输出/目标电压",    UnitKind::None,       "V",  0, 3.30,  m_solveModeIdx == 1}, aResetDefaults);
        configureRow(2, {"Rtop", "上反馈电阻 Rtop",  UnitKind::Resistance, "",   1, 31.25, m_solveModeIdx == 0 || m_solveModeIdx == 3}, aResetDefaults);
        configureRow(3, {"Rbot", "下反馈电阻 Rbot",  UnitKind::Resistance, "",   1, 10.0,  m_solveModeIdx == 2 || m_solveModeIdx == 3}, aResetDefaults);
        configureRow(4, {"Tol",  "电阻精度容差 ±%",  UnitKind::None,       "%",  0, 1.0,   false}, aResetDefaults);
        configureRow(5, {"Cff",  "前馈电容(选填)",   UnitKind::None,       "pF", 0, 22.0,  false}, aResetDefaults);
        configurePresets({
            {"FB 0.6V→3.3V",   [this]() { SelectSolveMode(0); setFieldBaseValue(0, 0.60);  setFieldBaseValue(1, 3.3); setFieldBaseValue(3, 10e3); }},
            {"FB 0.765V→3.3V", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 0.765); setFieldBaseValue(1, 3.3); setFieldBaseValue(3, 10e3); }},
            {"FB 0.8V→5.0V",   [this]() { SelectSolveMode(0); setFieldBaseValue(0, 0.80);  setFieldBaseValue(1, 5.0); setFieldBaseValue(3, 10e3); }},
            {"FB 1.25V→3.3V",  [this]() { SelectSolveMode(0); setFieldBaseValue(0, 1.25);  setFieldBaseValue(1, 3.3); setFieldBaseValue(3, 10e3); }},
        });
    }
    else if (id == "dcdc_inductor_ripple")
    {
        setModes({"反推：由目标纹波求电感 L", "正推：由已知电感求 ΔIL 与模式"});
        setVariants({"Buck 同步降压", "Boost 升压"});
        configureRow(0, {"Vin",  "输入电压",     UnitKind::None,       "V", 0, m_variantIdx == 0 ? 12.0 : 5.0,  false}, aResetDefaults);
        configureRow(1, {"Vout", "输出电压",     UnitKind::None,       "V", 0, m_variantIdx == 0 ? 3.3 : 12.0,  false}, aResetDefaults);
        configureRow(2, {"Iout", "最大负载电流", UnitKind::None,       "A", 0, m_variantIdx == 0 ? 2.0 : 1.0,   false}, aResetDefaults);
        configureRow(3, {"fsw",  "开关频率",     UnitKind::Frequency,  "",  1, 500.0, false}, aResetDefaults);
        configureRow(4, {"r%",   "电感纹波系数", UnitKind::None,       "%", 0, 30.0,  m_solveModeIdx == 1}, aResetDefaults);
        configureRow(5, {"L",    "功率电感值",   UnitKind::Inductance, "",  1, 6.8,   m_solveModeIdx == 0}, aResetDefaults);
        configurePresets({
            {"12V→3.3V 2A 500k", [this]() { SelectSolveMode(0); SelectVariant(0); setFieldBaseValue(0, 12.0); setFieldBaseValue(1, 3.3); setFieldBaseValue(2, 2.0); setFieldBaseValue(3, 500e3); setFieldBaseValue(4, 30.0); }},
            {"5V→12V 1A 400k",   [this]() { SelectSolveMode(0); SelectVariant(1); setFieldBaseValue(0, 5.0);  setFieldBaseValue(1, 12.0); setFieldBaseValue(2, 1.0); setFieldBaseValue(3, 400e3); setFieldBaseValue(4, 30.0); }},
        });
    }
    else if (id == "pcb_impedance")
    {
        setModes({"反推：由目标阻抗求线宽 W", "正推：由线宽 W 求特性阻抗 Z0"});
        setVariants({"表层微带", "内层带状", "共面 GCPW", "差分微带", "差分带状", "差分 GCPW"});
        const bool isDiff = (m_variantIdx >= 3);
        configureRow(0, {isDiff ? "Zdiff" : "Z0", isDiff ? "目标差分阻抗" : "目标单端阻抗", UnitKind::None, "Ω", 0, isDiff ? 90.0 : 50.0, m_solveModeIdx == 1}, aResetDefaults);
        configureRow(1, {"W",  "走线宽度 W",   UnitKind::Length, "", 0, 0.25,  m_solveModeIdx == 0}, aResetDefaults);
        configureRow(2, {"H",  "参考面介质厚 H", UnitKind::Length, "", 0, 0.20,  false}, aResetDefaults);
        configureRow(3, {"Er", "介质介电常数",  UnitKind::None,   "", 0, 4.2,   false}, aResetDefaults);
        configureRow(4, {"T",  "铜箔厚度 T",    UnitKind::Length, "", 0, 0.035, false}, aResetDefaults);
        configureRow(5, {isDiff ? "S" : "Cg", isDiff ? "差分线间距 S" : "地铜间距 Cg", UnitKind::Length, "", 0, 0.20, false}, aResetDefaults);
        configurePresets({
            {"50Ω 微带",     [this]() { SelectVariant(0); SelectSolveMode(0); setFieldBaseValue(0, 50.0); setFieldBaseValue(2, 0.20); setFieldBaseValue(3, 4.2); }},
            {"90Ω USB差分",  [this]() { SelectVariant(3); SelectSolveMode(0); setFieldBaseValue(0, 90.0); setFieldBaseValue(2, 0.20); setFieldBaseValue(5, 0.15); }},
            {"100Ω 高速差分", [this]() { SelectVariant(3); SelectSolveMode(0); setFieldBaseValue(0, 100.0); setFieldBaseValue(2, 0.20); setFieldBaseValue(5, 0.20); }},
            {"导入当前工程叠构", [this]() { loadProjectStackupIntoImpedance(); }},
        });
    }
    else if (id == "pcb_trace_current")
    {
        setModes({"反推：由电流求最小线宽 W", "正推：由线宽求安全载流 I"});
        setVariants({"外层表层铜箔", "内层铜箔"});
        configureRow(0, {"I",   "工作电流",   UnitKind::None,   "A",  0, 2.0,  m_solveModeIdx == 1}, aResetDefaults);
        configureRow(1, {"W",   "走线宽度 W", UnitKind::Length, "",   0, 0.50, m_solveModeIdx == 0}, aResetDefaults);
        configureRow(2, {"Oz",  "铜箔厚度",   UnitKind::None,   "oz", 0, 1.0,  false}, aResetDefaults);
        configureRow(3, {"ΔT",  "允许温升",   UnitKind::None,   "°C", 0, 10.0, false}, aResetDefaults);
        configureRow(4, {"Len", "走线长度",   UnitKind::Length, "",   0, 50.0, false}, aResetDefaults);
        hideUnusedRows(5);
        configurePresets({
            {"1A / 1oz / 10°C", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 1.0); setFieldBaseValue(2, 1.0); setFieldBaseValue(3, 10.0); }},
            {"3A / 1oz / 10°C", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 3.0); setFieldBaseValue(2, 1.0); setFieldBaseValue(3, 10.0); }},
            {"5A / 2oz / 15°C", [this]() { SelectSolveMode(0); setFieldBaseValue(0, 5.0); setFieldBaseValue(2, 2.0); setFieldBaseValue(3, 15.0); }},
        });
    }
    else  // unit_converter
    {
        setModes({"长度与铜厚 (mm⇄mil)", "射频功率 (dBm⇄mW⇄V)", "频率与波长 (f⇄T⇄λ)"});
        setVariants({});
        if (m_solveModeIdx == 0)
        {
            configureRow(0, {"mm",   "毫米 (mm)",      UnitKind::None, "mm",   0, 0.254, false}, aResetDefaults);
            configureRow(1, {"mil",  "密耳 (mil)",     UnitKind::None, "mil",  0, 10.0,  false}, aResetDefaults);
            configureRow(2, {"inch", "英寸 (inch)",    UnitKind::None, "in",   0, 0.01,  false}, aResetDefaults);
            configureRow(3, {"μm",   "微米 (μm)",      UnitKind::None, "μm",   0, 254.0, false}, aResetDefaults);
            configureRow(4, {"oz",   "铜厚等效 (oz)",  UnitKind::None, "oz",   0, 7.257, false}, aResetDefaults);
            hideUnusedRows(5);
            m_lastUnitEditRow = 0;
            configurePresets({
                {"4 mil",  [this]() { m_lastUnitEditRow = 1; setFieldBaseValue(1, 4.0); }},
                {"6 mil",  [this]() { m_lastUnitEditRow = 1; setFieldBaseValue(1, 6.0); }},
                {"10 mil", [this]() { m_lastUnitEditRow = 1; setFieldBaseValue(1, 10.0); }},
                {"1 oz",   [this]() { m_lastUnitEditRow = 4; setFieldBaseValue(4, 1.0); }},
                {"切换画布单位", [this]() { if (m_host) m_host->ToggleActiveEditorUnits(); }},
            });
        }
        else if (m_solveModeIdx == 1)
        {
            configureRow(0, {"dBm",  "射频功率 (dBm)", UnitKind::None, "dBm", 0, 20.0, false}, aResetDefaults);
            configureRow(1, {"mW",   "功率 (mW)",      UnitKind::None, "mW",  0, 100.0, false}, aResetDefaults);
            configureRow(2, {"Vrms", "有效值电压",     UnitKind::None, "V",   0, 2.236, false}, aResetDefaults);
            configureRow(3, {"Z0",   "系统阻抗",       UnitKind::None, "Ω",   0, 50.0,  false}, aResetDefaults);
            hideUnusedRows(4);
            m_lastUnitEditRow = 0;
            configurePresets({
                {"0 dBm (1mW)",   [this]() { m_lastUnitEditRow = 0; setFieldBaseValue(0, 0.0); }},
                {"10 dBm (10mW)", [this]() { m_lastUnitEditRow = 0; setFieldBaseValue(0, 10.0); }},
                {"20 dBm (100mW)", [this]() { m_lastUnitEditRow = 0; setFieldBaseValue(0, 20.0); }},
                {"30 dBm (1W)",   [this]() { m_lastUnitEditRow = 0; setFieldBaseValue(0, 30.0); }},
            });
        }
        else
        {
            configureRow(0, {"f",  "信号频率",   UnitKind::Frequency, "", 2, 2450.0, false}, aResetDefaults);
            configureRow(1, {"Er", "基板介电常数", UnitKind::None,     "", 0, 4.2,    false}, aResetDefaults);
            hideUnusedRows(2);
            configurePresets({
                {"100 MHz",   [this]() { setFieldBaseValue(0, 100e6); }},
                {"433 MHz",   [this]() { setFieldBaseValue(0, 433.92e6); }},
                {"2.45 GHz",  [this]() { setFieldBaseValue(0, 2.45e9); }},
                {"5.8 GHz",   [this]() { setFieldBaseValue(0, 5.8e9); }},
            });
        }
    }

    ApplyThemeMode(m_themeMode);
    recompute();
    Layout();
    Refresh(false);
}

void LIXTEEN_CALCULATOR_DIALOG::recompute()
{
    const std::string id = ActiveToolId();
    CalcVisualState vis;
    vis.tool_id     = id;
    vis.solve_mode  = m_solveModeIdx;
    vis.variant_idx = m_variantIdx;

    std::string heroVal = "--";
    std::string heroSub;
    std::ostringstream body;

    if (id == "rc_delay")
    {
        calc::RcDelayInput in;
        in.mode      = static_cast<calc::RcDelaySolveMode>(m_solveModeIdx);
        in.r_ohm     = readFieldBaseValue(0, 10e3);
        in.c_f       = readFieldBaseValue(1, 100e-9);
        in.vin_v     = readFieldBaseValue(2, 3.3);
        in.vth_v     = readFieldBaseValue(3, 2.0);
        in.t_delay_s = readFieldBaseValue(4, 1e-3);
        const auto res = calc::SolveRcDelay(in);

        vis.formula_title = "RC 阶跃充电公式与实时响应曲线";
        vis.formulas = {"V(t) = Vin · (1 - e^(-t / RC))", "t_delay = -R · C · ln(1 - Vth / Vin)"};
        vis.target_sym = (m_solveModeIdx == 1) ? "R" : (m_solveModeIdx == 2 ? "C" : "");

        if (res.ok)
        {
            if (m_solveModeIdx == 0) setFieldBaseValue(4, res.t_delay_s);
            else if (m_solveModeIdx == 1) setFieldBaseValue(0, res.r_ohm);
            else setFieldBaseValue(1, res.c_f);

            heroVal = (m_solveModeIdx == 0) ? ("t = " + FmtTime(res.t_delay_s))
                    : (m_solveModeIdx == 1) ? ("R = " + FmtOhm(res.r_ohm))
                                            : ("C = " + FmtFarad(res.c_f));
            heroSub = (m_solveModeIdx == 1) ? ("推荐 E96 标准电阻：" + FmtOhm(res.r_e96_ohm))
                    : (m_solveModeIdx == 2) ? ("推荐 E12 标准电容：" + FmtFarad(res.c_e12_f))
                                            : ("时间常数 τ = RC = " + FmtTime(res.tau_s));
            body << "时间常数 τ = R·C    : " << FmtTime(res.tau_s) << "\n"
                 << "阈值延迟 t_delay    : " << FmtTime(res.t_delay_s) << " (Vth/Vin=" << FmtNum(res.vth_ratio_pct, 1) << "%)\n"
                 << "10%~90% 上升时间 tr : " << FmtTime(res.t_10_90_s) << " (2.197·RC)\n"
                 << "等效低通截止频率 fc : " << FmtFreq(res.fc_hz) << "\n"
                 << "标准件推荐          : R=" << FmtOhm(res.r_e96_ohm) << " (E96)  |  C=" << FmtFarad(res.c_e12_f) << " (E12)";

            vis.val_a = FmtOhm(res.r_ohm);
            vis.val_b = FmtFarad(res.c_f);
            vis.val_c = FmtNum(in.vin_v, 2) + "V";
            vis.val_d = FmtNum(in.vth_v, 2) + "V";
            vis.val_e = FmtTime(res.t_delay_s);
            vis.plot_kind = CalcVisualState::PlotKind::RcStep;
            vis.x_data  = res.curve_t_s;
            vis.y1_data = res.curve_v;
            vis.mark_x  = res.t_delay_s;
            vis.mark_y  = in.vth_v;
            vis.plot_caption = "阶跃响应 V(t) · 交点 t=" + FmtTime(res.t_delay_s);
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "crystal_load_cap")
    {
        calc::CrystalCapInput in;
        in.mode         = static_cast<calc::CrystalCapSolveMode>(m_solveModeIdx);
        in.cl_target_pf = readFieldBaseValue(0, 12.0);
        in.c1_pf        = readFieldBaseValue(1, 18.0);
        in.c2_pf        = readFieldBaseValue(2, 18.0);
        in.c_stray_pf   = readFieldBaseValue(3, 3.0);
        in.freq_mhz     = readFieldBaseValue(4, 16.0);
        in.esr_ohm      = readFieldBaseValue(5, 60.0);
        const auto res = calc::SolveCrystalLoadCap(in);

        vis.formula_title = "石英晶体负载电容公式与符号定义";
        vis.formulas = {"CL = (C1 · C2) / (C1 + C2) + Cstray", "对称匹配时：C1 = C2 = 2 · (CL - Cstray)"};
        vis.sym_defs = {
            {"CL",     "晶体手册标称负载电容 (典型 8~20 pF)"},
            {"C1, C2", "外部匹配旁路电容 (优先选用 NP0 / C0G 材质)"},
            {"Cstray", "MCU 引脚 + PCB 走线寄生电容 (典型 2~5 pF)"},
            {"gm_crit", "起振临界跨导，MCU 跨导需 ≥ 5 × gm_crit"},
        };
        vis.engineering_tip = "晶振贴近 MCU 摆放，下方禁走其他信号线并完整包地";
        vis.target_sym = (m_solveModeIdx == 0) ? "C1" : "";

        if (res.ok)
        {
            if (m_solveModeIdx == 0) { setFieldBaseValue(1, res.c1_pf); setFieldBaseValue(2, res.c2_pf); }
            else setFieldBaseValue(0, res.cl_effective_pf);

            heroVal = (m_solveModeIdx == 0) ? ("C1 = C2 = " + FmtNum(res.c1_pf, 1) + " pF")
                                            : ("CL = " + FmtNum(res.cl_effective_pf, 2) + " pF");
            heroSub = "推荐 E12 标准 C0G 电容：" + FmtNum(res.c_std_e12_pf, 1) + " pF（实得 CL=" + FmtNum(res.cl_with_e12_pf, 2) + " pF）";
            body << "精确外部匹配电容    : C1=" << FmtNum(res.c1_pf, 2) << " pF, C2=" << FmtNum(res.c2_pf, 2) << " pF\n"
                 << "推荐标称值 (E12)    : " << FmtNum(res.c_std_e12_pf, 1) << " pF (偏差 " << FmtNum(res.cl_err_pf, 2) << " pF)\n"
                 << "有效负载电容 CL     : " << FmtNum(res.cl_effective_pf, 2) << " pF\n"
                 << "估算临界跨导 gm_crit: " << FmtNum(res.gm_crit_ms, 3) << " mA/V (推荐 MCU gm ≥ " << FmtNum(5.0 * res.gm_crit_ms, 2) << " mA/V)";

            vis.val_a = FmtNum(res.c1_pf, 1) + "pF";
            vis.val_b = FmtNum(res.c2_pf, 1) + "pF";
            vis.val_c = FmtNum(in.c_stray_pf, 1) + "pF";
            vis.val_d = FmtNum(in.freq_mhz, 2) + "MHz";
            vis.val_e = FmtNum(res.cl_effective_pf, 2) + "pF";
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "resistor_divider")
    {
        calc::DividerInput in;
        in.mode       = static_cast<calc::DividerSolveMode>(m_solveModeIdx);
        in.vin_v      = readFieldBaseValue(0, 12.0);
        in.vout_v     = readFieldBaseValue(1, 3.3);
        in.r1_ohm     = readFieldBaseValue(2, 27e3);
        in.r2_ohm     = readFieldBaseValue(3, 10e3);
        in.r_load_ohm = readFieldBaseValue(4, 0.0);
        in.r_total_pref_ohm = std::max(5000.0, in.r1_ohm + in.r2_ohm);
        const auto res = calc::SolveResistorDivider(in);

        vis.formula_title = "电阻分压与戴维南等效公式";
        vis.formulas = {"Vout = Vin · (R2 || RL) / (R1 + R2 || RL)", "Rth = R1 || R2 || RL   |   Iq = Vin / (R1 + R2||RL)"};
        vis.sym_defs = {
            {"R1, R2", "上/下分压电阻（推荐 1% 精度 E96 序列）"},
            {"RL",     "后级输入负载阻抗（0 表示高阻开路）"},
            {"Rth",    "戴维南等效内阻（接 ADC 时建议 < 10 kΩ）"},
            {"Iq",     "分压支路静态漏电流与单颗电阻功耗"},
        };
        vis.engineering_tip = "ADC 采样分压建议在 Vout 对地并联 10nF~100nF 滤波电容";
        vis.target_sym = (m_solveModeIdx == 1) ? "R1" : (m_solveModeIdx == 2 ? "R2" : "");

        if (res.ok)
        {
            if (m_solveModeIdx == 0) setFieldBaseValue(1, res.vout_v);
            else if (m_solveModeIdx == 1) setFieldBaseValue(2, res.r1_ohm);
            else if (m_solveModeIdx == 2) setFieldBaseValue(3, res.r2_ohm);
            else { setFieldBaseValue(2, res.r1_ohm); setFieldBaseValue(3, res.r2_ohm); }

            heroVal = (m_solveModeIdx == 0) ? ("Vout = " + FmtNum(res.vout_v, 4) + " V")
                    : (m_solveModeIdx == 1) ? ("R1 = " + FmtOhm(res.r1_ohm))
                    : (m_solveModeIdx == 2) ? ("R2 = " + FmtOhm(res.r2_ohm))
                                            : ("R1=" + FmtOhm(res.r1_ohm) + " / R2=" + FmtOhm(res.r2_ohm));
            heroSub = "E96 实得 Vout = " + FmtNum(res.vout_e96_v, 4) + " V（偏差 " + FmtNum(res.vout_err_pct, 2) + "%）";
            body << "戴维南内阻 Rth  : " << FmtOhm(res.r_thevenin_ohm) << "   衰减: " << FmtNum(res.attenuation_db, 2) << " dB\n"
                 << "静态电流 Iq     : " << FmtNum(res.iq_ma, 3) << " mA   功耗: P1=" << FmtNum(res.p_r1_mw, 2) << "mW, P2=" << FmtNum(res.p_r2_mw, 2) << "mW\n";
            if (!res.e96_pairs.empty())
            {
                body << "最佳 E96 1% 组合推荐：\n";
                for (std::size_t k = 0; k < res.e96_pairs.size(); ++k)
                {
                    const auto& p = res.e96_pairs[k];
                    body << "  #" << (k + 1) << " R1=" << FmtOhm(p.r1_ohm) << ", R2=" << FmtOhm(p.r2_ohm)
                         << " → " << FmtNum(p.actual_v, 4) << "V (" << FmtNum(p.error_pct, 2) << "%)\n";
                }
            }
            vis.val_a = FmtOhm(res.r1_ohm);
            vis.val_b = FmtOhm(res.r2_ohm);
            vis.val_c = FmtNum(in.vin_v, 2) + "V";
            vis.val_d = FmtNum(res.vout_v, 3) + "V";
            vis.val_e = (in.r_load_ohm > 0.0) ? FmtOhm(in.r_load_ohm) : "开路";
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "parallel_resistor")
    {
        calc::ParallelRInput in;
        in.mode = static_cast<calc::ParallelRSolveMode>(m_solveModeIdx);
        in.r1_ohm = readFieldBaseValue(0, 10e3);
        in.r2_ohm = readFieldBaseValue(1, 10e3);
        if (m_solveModeIdx == 0)
        {
            in.r3_ohm = m_variantIdx >= 1 ? readFieldBaseValue(2, 0.0) : 0.0;
            in.r4_ohm = m_variantIdx >= 2 ? readFieldBaseValue(3, 0.0) : 0.0;
            in.v_applied_v = readFieldBaseValue(4, 5.0);
        }
        else
        {
            in.r_target_ohm = readFieldBaseValue(2, 3.3e3);
            in.v_applied_v  = readFieldBaseValue(3, 5.0);
        }
        const auto res = calc::SolveParallelResistor(in);

        vis.formula_title = "等效并联电阻正反算公式";
        vis.formulas = {"1 / Req = 1/R1 + 1/R2 + ... + 1/Rn", "反推补并电阻：R2 = (R1 · Req) / (R1 - Req)"};
        vis.sym_defs = {
            {"Req", "多支路并联后的等效总阻值（恒小于最小支路）"},
            {"R2",  "为将现有 R1 调低至目标 Req 所需并联的电阻"},
            {"Ptot", "外加电压 V 下的总散热功耗"},
        };
        vis.engineering_tip = "采样/功率电阻两颗同值并联可实现功耗平分与温漂均衡";
        vis.target_sym = (m_solveModeIdx == 1) ? "R2" : "";

        if (res.ok)
        {
            if (m_solveModeIdx == 1) setFieldBaseValue(1, res.r2_solved_ohm);
            heroVal = (m_solveModeIdx == 0) ? ("Req = " + FmtOhm(res.r_eq_ohm))
                                            : ("补并 R2 = " + FmtOhm(res.r2_solved_ohm));
            heroSub = (m_solveModeIdx == 1)
                          ? ("E96 标准 R2=" + FmtOhm(res.r2_e96_ohm) + "（实得 Req=" + FmtOhm(res.r_eq_with_e96) + ", " + FmtNum(res.err_pct, 2) + "%）")
                          : ("等效串联总阻 Rser = " + FmtOhm(res.r_series_ohm));
            body << "并联等效阻值 Req : " << FmtOhm(res.r_eq_ohm) << " (" << res.active_count << " 支路)\n"
                 << "总工作电流 Itot  : " << FmtNum(res.total_i_ma, 3) << " mA (@ " << FmtNum(in.v_applied_v, 2) << " V)\n"
                 << "总散热功耗 Ptot  : " << FmtNum(res.total_p_mw, 2) << " mW\n"
                 << "最接近 E96 单颗  : " << FmtOhm(res.r2_e96_ohm);
            vis.val_a = FmtOhm(in.r1_ohm);
            vis.val_b = FmtOhm(m_solveModeIdx == 1 ? res.r2_solved_ohm : in.r2_ohm);
            vis.val_c = (in.r3_ohm > 0.0) ? FmtOhm(in.r3_ohm) : "";
            vis.val_d = (in.r4_ohm > 0.0) ? FmtOhm(in.r4_ohm) : "";
            vis.val_e = FmtOhm(res.r_eq_ohm);
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "parallel_capacitor")
    {
        calc::CapCombInput in;
        in.mode = static_cast<calc::CapCombSolveMode>(m_solveModeIdx);
        in.c1_f = readFieldBaseValue(0, 100e-9);
        in.c2_f = readFieldBaseValue(1, 100e-9);
        if (m_solveModeIdx == 0)
        {
            in.c3_f = readFieldBaseValue(2, 0.0);
            in.c4_f = readFieldBaseValue(3, 0.0);
        }
        else in.c_target_f = readFieldBaseValue(2, 150e-9);
        const auto res = calc::SolveCapacitorCombination(in);

        vis.formula_title = "电容并联与串联等效公式";
        vis.formulas = {"并联：Cpar = C1 + C2 + ... + Cn", "串联：1 / Cser = 1/C1 + 1/C2 + ... + 1/Cn"};
        vis.sym_defs = {
            {"Cpar", "并联容量直接相加，且可降低等效 ESR/ESL"},
            {"Cser", "串联容量减小，常用于提升耐压或微调高频容值"},
            {"C2",   "反推所需并联补容 (Ceq-C1) 或串联降容"},
        };
        vis.engineering_tip = "电源去耦优先大小电容并联（如 10μF + 100nF）拓宽低阻频段";
        vis.target_sym = (m_solveModeIdx != 0) ? "C2" : "";

        if (res.ok)
        {
            if (m_solveModeIdx != 0) setFieldBaseValue(1, res.c2_solved_f);
            heroVal = (m_solveModeIdx == 0) ? ("并联 " + FmtFarad(res.c_parallel_f))
                    : (m_solveModeIdx == 1) ? ("并联补容 C2 = " + FmtFarad(res.c2_solved_f))
                                            : ("串联降容 C2 = " + FmtFarad(res.c2_solved_f));
            heroSub = (m_solveModeIdx == 0)
                          ? ("若改用串联：Cser = " + FmtFarad(res.c_series_f))
                          : ("E12 推荐 C2=" + FmtFarad(res.c2_e12_f) + "（实得 " + FmtFarad(res.c_with_e12_f) + ", " + FmtNum(res.err_pct, 2) + "%）");
            body << "并联等效总容 Cpar : " << FmtFarad(res.c_parallel_f) << "\n"
                 << "串联等效总容 Cser : " << FmtFarad(res.c_series_f) << "\n"
                 << "E12 标准推荐      : " << FmtFarad(res.c2_e12_f);
            vis.val_a = FmtFarad(in.c1_f);
            vis.val_b = FmtFarad(m_solveModeIdx != 0 ? res.c2_solved_f : in.c2_f);
            vis.val_e = FmtFarad(m_solveModeIdx == 2 ? res.c_series_f : res.c_parallel_f);
            vis.val_f = FmtFarad(res.c_series_f);
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "led_i2c_resistor")
    {
        calc::LedI2cInput in;
        in.mode = static_cast<calc::LedI2cMode>(m_solveModeIdx);
        if (m_solveModeIdx < 2)
        {
            in.vs_v  = readFieldBaseValue(0, 3.3);
            in.vf_v  = readFieldBaseValue(1, 2.0);
            in.if_ma = readFieldBaseValue(2, 10.0);
            in.r_ohm = readFieldBaseValue(3, 130.0);
        }
        else
        {
            in.vs_v      = readFieldBaseValue(0, 3.3);
            in.vol_max_v = readFieldBaseValue(1, 0.4);
            in.iol_ma    = readFieldBaseValue(2, 3.0);
            in.cbus_pf   = readFieldBaseValue(3, 100.0);
            in.tr_max_ns = readFieldBaseValue(4, 300.0);
        }
        const auto res = calc::SolveLedOrI2c(in);
        if (m_solveModeIdx < 2)
        {
            vis.formula_title = "LED 串联限流电阻公式";
            vis.formulas = {"R = (Vs - Vf) / If", "P_R = (Vs - Vf) · If"};
            vis.sym_defs = {{"Vs", "供电电压 (V)"}, {"Vf", "LED 正向压降 (红~1.9V, 绿/蓝/白~3.0V)"}, {"If", "目标正向电流 (指示灯常用 2~10 mA)"}};
            vis.target_sym = (m_solveModeIdx == 0) ? "R" : "";
        }
        else
        {
            vis.formula_title = "I2C 总线上拉电阻边界 (NXP UM10204)";
            vis.formulas = {"Rp_min = (VDD - VOL_max) / IOL", "Rp_max = tr_max / (0.8473 · Cbus)"};
            vis.sym_defs = {{"Rp_min", "灌电流安全下限，低于此值低电平抬高"}, {"Rp_max", "上升沿时间上限，高于此值波形圆角超标"}, {"Cbus", "总线走线 + 引脚总寄生电容 (pF)"}};
            vis.target_sym = "Rp";
        }
        if (res.ok)
        {
            if (m_solveModeIdx == 0)
            {
                setFieldBaseValue(3, res.r_exact_ohm);
                heroVal = "R = " + FmtOhm(res.r_exact_ohm);
                heroSub = "推荐 E24 标准电阻：" + FmtOhm(res.r_e24_ohm);
                body << "电阻功耗 P_R : " << FmtNum(res.p_res_mw, 2) << " mW (0402/0603 均满足)\n"
                     << "LED 功耗     : " << FmtNum(res.p_led_mw, 2) << " mW\n"
                     << "工作电流 If  : " << FmtNum(res.if_ma, 2) << " mA";
                vis.val_a = FmtNum(in.vs_v, 1) + "V"; vis.val_b = FmtOhm(res.r_exact_ohm);
                vis.val_c = FmtNum(in.vf_v, 1) + "V"; vis.val_d = FmtNum(res.if_ma, 1) + "mA";
            }
            else if (m_solveModeIdx == 1)
            {
                setFieldBaseValue(2, res.if_ma);
                heroVal = "If = " + FmtNum(res.if_ma, 2) + " mA";
                heroSub = "电阻散热功耗 " + FmtNum(res.p_res_mw, 2) + " mW";
                body << "限流电阻 R   : " << FmtOhm(res.r_exact_ohm) << "\n"
                     << "LED 功耗     : " << FmtNum(res.p_led_mw, 2) << " mW";
                vis.val_a = FmtNum(in.vs_v, 1) + "V"; vis.val_b = FmtOhm(res.r_exact_ohm);
                vis.val_c = FmtNum(in.vf_v, 1) + "V"; vis.val_d = FmtNum(res.if_ma, 1) + "mA";
            }
            else
            {
                heroVal = "推荐 Rp = " + FmtOhm(res.i2c_rrec_ohm);
                heroSub = "合法范围：" + FmtOhm(res.i2c_rmin_ohm) + " ~ " + FmtOhm(res.i2c_rmax_ohm);
                body << "最小阻值 Rp_min : " << FmtOhm(res.i2c_rmin_ohm) << "\n"
                     << "最大阻值 Rp_max : " << FmtOhm(res.i2c_rmax_ohm) << "\n"
                     << "几何均值推荐值  : " << FmtOhm(res.i2c_rrec_ohm) << " (E24)\n";
                if (!res.error.empty()) body << "告警: " << res.error;
                vis.val_a = FmtNum(in.vs_v, 1) + "V"; vis.val_b = FmtOhm(res.i2c_rrec_ohm);
                vis.val_c = FmtNum(in.cbus_pf, 0) + "pF";
            }
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "lc_resonance")
    {
        calc::LcResInput in;
        in.mode      = static_cast<calc::LcResSolveMode>(m_solveModeIdx);
        in.l_h       = readFieldBaseValue(0, 10e-6);
        in.c_f       = readFieldBaseValue(1, 100e-9);
        in.f0_hz     = readFieldBaseValue(2, 159.15e3);
        in.r_ser_ohm = readFieldBaseValue(3, 1.0);
        const auto res = calc::SolveLcResonance(in);

        vis.formula_title = "LC 谐振回路核心公式";
        vis.formulas = {"f0 = 1 / (2π · √(L · C))", "Z0 = √(L / C)   |   Q = Z0 / Rs   |   BW = f0 / Q"};
        vis.sym_defs = {
            {"f0", "串联/并联 LC 固有谐振频率 (XL = XC)"},
            {"Z0", "谐振回路特征阻抗 (Ω)"},
            {"Q",  "有载品质因数，越高选择性越尖锐"},
            {"BW", "-3 dB 谐振通带宽度 (f0 / Q)"},
        };
        vis.engineering_tip = "高频 LC 匹配需计入电感自谐振频率 SRF ≥ 3×f0";
        vis.target_sym = (m_solveModeIdx == 1) ? "L" : (m_solveModeIdx == 2 ? "C" : "");

        if (res.ok)
        {
            if (m_solveModeIdx == 0) setFieldBaseValue(2, res.f0_hz);
            else if (m_solveModeIdx == 1) setFieldBaseValue(0, res.l_h);
            else setFieldBaseValue(1, res.c_f);

            heroVal = (m_solveModeIdx == 0) ? ("f0 = " + FmtFreq(res.f0_hz))
                    : (m_solveModeIdx == 1) ? ("L = " + FmtHenry(res.l_h))
                                            : ("C = " + FmtFarad(res.c_f));
            heroSub = "特征阻抗 Z0 = " + FmtOhm(res.z0_ohm) + "  ·  Q = " + FmtNum(res.q_factor, 2);
            body << "谐振频率 f0    : " << FmtFreq(res.f0_hz) << "\n"
                 << "谐振感抗/容抗  : XL = XC = " << FmtOhm(res.xl_at_f0) << "\n"
                 << "品质因数 Q     : " << FmtNum(res.q_factor, 2) << "\n"
                 << "-3 dB 带宽 BW  : " << FmtFreq(res.bw_hz);
            vis.val_a = FmtHenry(res.l_h);
            vis.val_b = FmtFarad(res.c_f);
            vis.val_c = FmtFreq(res.f0_hz);
            vis.val_d = FmtOhm(res.z0_ohm);
            vis.val_e = FmtNum(res.q_factor, 2);
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "rc_rl_filter")
    {
        calc::SimpleFilterInput in;
        in.kind      = static_cast<calc::SimpleFilterKind>(m_variantIdx);
        in.mode      = static_cast<calc::SimpleFilterSolveMode>(m_solveModeIdx);
        in.r_ohm     = readFieldBaseValue(0, 1000.0);
        const bool isRc = (m_variantIdx < 2);
        if (isRc) in.c_f = readFieldBaseValue(1, 100e-9);
        else      in.l_h = readFieldBaseValue(1, 10e-6);
        in.fc_hz     = readFieldBaseValue(2, 1591.55);
        in.f_test_hz = readFieldBaseValue(3, 10e3);
        const auto res = calc::SolveSimpleFilter(in);

        vis.formula_title = "一阶滤波器公式与实时幅频波特图";
        vis.formulas = {isRc ? "fc (-3 dB) = 1 / (2π · R · C)" : "fc (-3 dB) = R / (2π · L)",
                        "阻带滚降斜率：-20 dB / 十倍频程"};
        vis.target_sym = (m_solveModeIdx == 1) ? "R" : (m_solveModeIdx == 2 ? (isRc ? "C" : "L") : "");

        if (res.ok)
        {
            if (m_solveModeIdx == 0) setFieldBaseValue(2, res.fc_hz);
            else if (m_solveModeIdx == 1) setFieldBaseValue(0, res.r_ohm);
            else setFieldBaseValue(1, isRc ? res.c_f : res.l_h);

            heroVal = (m_solveModeIdx == 0) ? ("fc = " + FmtFreq(res.fc_hz))
                    : (m_solveModeIdx == 1) ? ("R = " + FmtOhm(res.r_ohm))
                                            : (isRc ? ("C = " + FmtFarad(res.c_f)) : ("L = " + FmtHenry(res.l_h)));
            heroSub = "测试频点 " + FmtFreq(in.f_test_hz) + " 处增益：" + FmtNum(res.gain_test_db, 2) + " dB · 相移 " + FmtNum(res.phase_test_deg, 1) + "°";
            body << "截止频率 fc (-3dB) : " << FmtFreq(res.fc_hz) << "\n"
                 << "时间常数 τ         : " << FmtTime(res.tau_s) << "\n"
                 << "测试点幅频增益     : " << FmtNum(res.gain_test_db, 2) << " dB (" << FmtNum(res.phase_test_deg, 1) << "°)\n"
                 << "标准件推荐         : R=" << FmtOhm(res.r_e96_ohm) << (isRc ? (" | C=" + FmtFarad(res.c_e12_f)) : (" | L=" + FmtHenry(calc::SnapToE12(res.l_h))));

            vis.val_a = FmtOhm(res.r_ohm);
            vis.val_b = FmtFarad(res.c_f);
            vis.val_c = FmtHenry(res.l_h);
            vis.val_d = FmtFreq(res.fc_hz);
            vis.plot_kind = CalcVisualState::PlotKind::FilterBode;
            vis.x_data  = res.bode_freqs_hz;
            vis.y1_data = res.bode_mag_db;
            vis.mark_x  = res.fc_hz;
            vis.plot_caption = "Bode |H(f)| (dB) · fc=" + FmtFreq(res.fc_hz);
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "pi_bandpass_filter")
    {
        calc::PiBpfInput in;
        in.mode   = static_cast<calc::PiBpfSolveMode>(m_solveModeIdx);
        in.approx = static_cast<calc::PiBpfApprox>(m_variantIdx);
        if (m_solveModeIdx == 0)
        {
            in.f0_hz  = readFieldBaseValue(0, 100e6);
            in.bw_hz  = readFieldBaseValue(1, 20e6);
            in.z0_ohm = readFieldBaseValue(2, 50.0);
        }
        else
        {
            in.cp1_f  = readFieldBaseValue(0, 159.15e-12);
            in.lp1_h  = readFieldBaseValue(1, 15.915e-9);
            in.ls_h   = readFieldBaseValue(2, 795.77e-9);
            in.cs_f   = readFieldBaseValue(3, 3.183e-12);
            in.cp2_f  = readFieldBaseValue(4, 159.15e-12);
            in.lp2_h  = readFieldBaseValue(5, 15.915e-9);
            in.z0_ohm = 50.0;
        }
        const auto res = calc::SolvePiBandpassFilter(in);

        vis.formula_title = "三阶 Π 型带通综合与精确 ABCD S21(f)";
        vis.formulas = {"Cp=g/(Z0·Δω), Lp=Z0·Δω/(g·ω0²)", "Ls=g2·Z0/Δω,  Cs=Δω/(g2·Z0·ω0²)"};

        if (res.ok)
        {
            heroVal = "f0 = " + FmtFreq(res.f0_hz);
            heroSub = "通带 [" + FmtFreq(res.fl_3db_hz) + " ~ " + FmtFreq(res.fh_3db_hz) + "] · BW=" + FmtFreq(res.bw_3db_hz) + " · Q=" + FmtNum(res.q_loaded, 2);
            body << "左并联臂 (P1) : Cp1=" << FmtFarad(res.cp1_f) << " || Lp1=" << FmtHenry(res.lp1_h) << "\n"
                 << "中串联臂 (主) : Ls=" << FmtHenry(res.ls_h)  << " -- Cs=" << FmtFarad(res.cs_f) << "\n"
                 << "右并联臂 (P2) : Cp2=" << FmtFarad(res.cp2_f) << " || Lp2=" << FmtHenry(res.lp2_h) << "\n"
                 << "中心插损 IL   : " << FmtNum(res.il_at_f0_db, 2) << " dB | 2f0抑制: " << FmtNum(res.rej_2f0_db, 1) << " dB";

            vis.val_a = FmtFarad(res.cp1_f);
            vis.val_b = FmtHenry(res.lp1_h);
            vis.val_c = FmtHenry(res.ls_h);
            vis.val_d = FmtFarad(res.cs_f);
            vis.val_e = FmtFarad(res.cp2_f);
            vis.val_f = FmtHenry(res.lp2_h);
            vis.plot_kind = CalcVisualState::PlotKind::PiBpfS21;
            vis.x_data  = res.freqs_hz;
            vis.y1_data = res.s21_db;
            vis.y2_data = res.s11_db;
            vis.mark_x  = res.f0_hz;
            vis.plot_caption = "S21(绿) / S11(橙) · fL=" + FmtFreq(res.fl_3db_hz) + ", fH=" + FmtFreq(res.fh_3db_hz);
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "dcdc_fb_divider")
    {
        calc::DcdcFbInput in;
        in.mode     = DcdcModeForButton(m_solveModeIdx);
        in.vfb_v    = readFieldBaseValue(0, 0.80);
        in.vout_v   = readFieldBaseValue(1, 3.30);
        in.rtop_ohm = readFieldBaseValue(2, 31.25e3);
        in.rbot_ohm = readFieldBaseValue(3, 10e3);
        in.tol_pct  = readFieldBaseValue(4, 1.0);
        in.cff_pf   = readFieldBaseValue(5, 22.0);
        const auto res = calc::SolveDcdcFbDivider(in);

        vis.formula_title = "DC-DC 反馈分压与前馈零极点公式";
        vis.formulas = {"Vout = Vfb · (1 + Rtop / Rbot)", "fz = 1/(2π·Rtop·Cff)  |  fp = 1/(2π·(Rtop||Rbot)·Cff)"};
        vis.sym_defs = {
            {"Vfb",  "芯片内部基准电压 (常见 0.6V / 0.765V / 0.8V / 1.25V)"},
            {"Rtop", "上反馈电阻（优先固定 Rbot=10kΩ 反推 Rtop）"},
            {"Rbot", "下反馈电阻（过小增功耗，过大易受 SW 噪声干扰）"},
            {"Cff",  "并联在 Rtop 两端的前馈电容，提升相位裕度与瞬态响应"},
        };
        vis.engineering_tip = "FB 分压电阻紧贴芯片 FB 引脚放置，远离 SW 开关电感节点";
        vis.target_sym = (m_solveModeIdx == 0) ? "Rtop" : (m_solveModeIdx == 2 ? "Rbot" : "");

        if (res.ok)
        {
            if (m_solveModeIdx == 0) setFieldBaseValue(2, res.rtop_ohm);
            else if (m_solveModeIdx == 1) setFieldBaseValue(1, res.vout_v);
            else if (m_solveModeIdx == 2) setFieldBaseValue(3, res.rbot_ohm);
            else { setFieldBaseValue(2, res.rtop_ohm); setFieldBaseValue(3, res.rbot_ohm); }

            heroVal = (m_solveModeIdx == 1) ? ("Vout = " + FmtNum(res.vout_v, 4) + " V")
                    : (m_solveModeIdx == 0) ? ("Rtop = " + FmtOhm(res.rtop_ohm))
                    : (m_solveModeIdx == 2) ? ("Rbot = " + FmtOhm(res.rbot_ohm))
                                            : ("Rtop=" + FmtOhm(res.rtop_ohm) + " / Rbot=" + FmtOhm(res.rbot_ohm));
            heroSub = "E96 实得 Vout=" + FmtNum(res.vout_e96_v, 4) + " V (" + FmtNum(res.vout_err_pct, 2) + "%) · 最坏容差 [" +
                      FmtNum(res.vout_min_tol_v, 3) + "~" + FmtNum(res.vout_max_tol_v, 3) + "V]";
            body << "反馈电流 Ifb    : " << FmtNum(res.ifb_ua, 1) << " μA   分压功耗: " << FmtNum(res.p_div_mw, 3) << " mW\n";
            if (res.cff_fz_khz > 0.0)
                body << "前馈零/极点     : fz=" << FmtNum(res.cff_fz_khz, 2) << " kHz, fp=" << FmtNum(res.cff_fp_khz, 2) << " kHz\n";
            if (!res.e96_pairs.empty())
            {
                body << "最佳 E96 1% 反馈电阻组合：\n";
                for (std::size_t k = 0; k < res.e96_pairs.size(); ++k)
                {
                    const auto& p = res.e96_pairs[k];
                    body << "  #" << (k + 1) << " Rtop=" << FmtOhm(p.r1_ohm) << ", Rbot=" << FmtOhm(p.r2_ohm)
                         << " → " << FmtNum(p.actual_v, 4) << "V (" << FmtNum(p.error_pct, 2) << "%)\n";
                }
            }
            vis.val_a = FmtOhm(res.rtop_ohm);
            vis.val_b = FmtOhm(res.rbot_ohm);
            vis.val_c = FmtNum(in.vfb_v, 3) + "V";
            vis.val_d = FmtNum(res.vout_v, 2) + "V";
            vis.val_e = FmtNum(in.cff_pf, 0) + " pF";
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "dcdc_inductor_ripple")
    {
        calc::DcdcPowerInput in;
        in.topo       = static_cast<calc::DcdcPowerTopo>(m_variantIdx);
        in.mode       = static_cast<calc::DcdcPowerSolveMode>(m_solveModeIdx);
        in.vin_v      = readFieldBaseValue(0, 12.0);
        in.vout_v     = readFieldBaseValue(1, 3.3);
        in.iout_a     = readFieldBaseValue(2, 2.0);
        in.fsw_hz     = readFieldBaseValue(3, 500e3);
        in.ripple_pct = readFieldBaseValue(4, 30.0);
        in.l_h        = readFieldBaseValue(5, 6.8e-6);
        const auto res = calc::SolveDcdcInductor(in);

        const bool isBoost = (m_variantIdx == 1);
        vis.formula_title = isBoost ? "Boost 升压电感与纹波公式" : "Buck 降压电感与纹波公式";
        vis.formulas = {
            isBoost ? "L = Vin · D / (fsw · ΔIL) ,  D = 1 - Vin·η/Vout"
                    : "L = Vout · (Vin - Vout) / (Vin · fsw · ΔIL)",
            "Ipeak = IL_avg + ΔIL/2  |  推荐 Isat ≥ 1.3 × Ipeak",
        };
        vis.sym_defs = {
            {"ΔIL",  "电感峰峰值纹波电流（工程典型取 20%~40%）"},
            {"Ipeak", "电感峰值电流，决定磁芯防饱和余量"},
            {"Isat", "推荐功率电感饱和电流（≥ 1.3×Ipeak）"},
            {"Cout", "满足 20 mV 输出纹波所需最小等效容值"},
        };
        vis.engineering_tip = "大电流功率回路（输入电容-开关管-地）面积务必最小化";
        vis.target_sym = (m_solveModeIdx == 0) ? "L" : "";

        if (res.ok)
        {
            if (m_solveModeIdx == 0) setFieldBaseValue(5, res.l_h);
            else setFieldBaseValue(4, res.ripple_pct);
            heroVal = (m_solveModeIdx == 0) ? ("L = " + FmtHenry(res.l_h))
                                            : ("ΔIL = " + FmtNum(res.delta_il_a, 3) + " A (" + FmtNum(res.ripple_pct, 1) + "%)");
            heroSub = "推荐标准电感：" + FmtHenry(res.l_std_h) + " · 饱和电流 Isat ≥ " + FmtNum(res.i_sat_rec_a, 2) + " A";
            body << "占空比 Duty     : " << FmtNum(res.duty_cycle * 100.0, 1) << "%   工作模式: " << (res.is_ccm ? "CCM (连续)" : "DCM (断续)") << "\n"
                 << "平均/纹波电流   : IL_avg=" << FmtNum(res.il_avg_a, 2) << " A,  ΔIL=" << FmtNum(res.delta_il_a, 3) << " A (" << FmtNum(res.ripple_pct, 1) << "%)\n"
                 << "峰值/有效值电流 : Ipeak=" << FmtNum(res.i_peak_a, 2) << " A,  Irms=" << FmtNum(res.i_rms_a, 2) << " A\n"
                 << "最小输出电容    : Cout ≥ " << FmtNum(res.cout_min_uf, 1) << " μF (按 20mV 纹波计，MLCC 需留直流偏压降额)";
            vis.val_a = FmtNum(in.vin_v, 1) + "V";
            vis.val_b = FmtNum(in.vout_v, 1) + "V";
            vis.val_c = FmtHenry(res.l_h);
            vis.val_d = "≥" + FmtNum(res.cout_min_uf, 0) + "μF";
            vis.val_e = "Duty=" + FmtNum(res.duty_cycle * 100.0, 1) + "% · Ipeak=" + FmtNum(res.i_peak_a, 2) + "A · " + (res.is_ccm ? "CCM" : "DCM");
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else if (id == "pcb_impedance")
    {
        static const lixteen::pcb::ImpedanceModelKind kModels[6] = {
            lixteen::pcb::ImpedanceModelKind::CoatedMicrostrip,
            lixteen::pcb::ImpedanceModelKind::InnerStripline,
            lixteen::pcb::ImpedanceModelKind::OuterGcpwSingle,
            lixteen::pcb::ImpedanceModelKind::OuterDiffMicrostrip,
            lixteen::pcb::ImpedanceModelKind::InnerDiffStripline,
            lixteen::pcb::ImpedanceModelKind::OuterGcpwDiff,
        };
        calc::PcbImpInput in;
        in.mode             = m_solveModeIdx == 0 ? calc::PcbImpSolveMode::ReverseWidth
                                                 : calc::PcbImpSolveMode::ForwardZ0;
        in.model            = kModels[std::clamp(m_variantIdx, 0, 5)];
        in.is_differential  = (m_variantIdx >= 3);
        in.target_ohms      = readFieldBaseValue(0, in.is_differential ? 90.0 : 50.0);
        in.width_mm         = readFieldBaseValue(1, 0.25);
        in.h1_mm            = readFieldBaseValue(2, 0.20);
        in.h2_mm            = in.h1_mm;
        in.er               = readFieldBaseValue(3, 4.2);
        in.cu_thickness_mm  = readFieldBaseValue(4, 0.035);
        in.gap_mm           = readFieldBaseValue(5, 0.20);
        in.cpw_ground_gap_mm = in.gap_mm;
        const auto res = calc::SolvePcbImpedance(in);

        vis.formula_title = "PCB 传输线场解模型与叠构定义";
        vis.formulas = {
            in.is_differential ? "Zdiff = 2 · Zodd = 2·Z0·(1 - 0.48·e^(-0.96·S/H))" : "Z0 = (87 / √(Er_eff+1.41)) · ln(5.98H / (0.8W+T))",
            "td = √(Er_eff) / c0  (FR4 典型 6.0~6.8 ps/mm)",
        };
        vis.sym_defs = {
            {"W",  "走线宽度 (mm / mil)，加宽线宽降低阻抗"},
            {"S",  "差分对线边间距 (mm / mil)，拉近间距降低 Zdiff"},
            {"H",  "走线至邻近完整参考地/电源平面的介质厚度"},
            {"T",  "铜箔厚度 (0.5oz≈0.0175mm, 1oz≈0.035mm)"},
        };
        vis.engineering_tip = "点击「导入当前工程叠构」可直接同步板厂真实叠构 H/Er/T";
        vis.target_sym = (m_solveModeIdx == 0) ? "W" : "";

        if (res.ok)
        {
            if (m_solveModeIdx == 0) setFieldBaseValue(1, res.width_mm);
            else setFieldBaseValue(0, res.z_ohms);

            heroVal = (m_solveModeIdx == 0)
                          ? ("W = " + FmtNum(res.width_mm, 3) + " mm (" + FmtNum(res.width_mil, 2) + " mil)")
                          : ((in.is_differential ? "Zdiff = " : "Z0 = ") + FmtNum(res.z_ohms, 2) + " Ω");
            heroSub = "实测阻抗 " + FmtNum(res.z_ohms, 2) + " Ω · 有效 Er=" + FmtNum(res.eff_er, 2) + " · 延迟 " + FmtNum(res.delay_ps_mm, 2) + " ps/mm";
            body << "走线宽度 W      : " << FmtNum(res.width_mm, 3) << " mm  (" << FmtNum(res.width_mil, 2) << " mil)\n";
            if (in.is_differential)
                body << "差分间距 S      : " << FmtNum(res.gap_mm, 3) << " mm  (" << FmtNum(res.gap_mil, 2) << " mil)\n"
                     << "奇模/偶模阻抗   : Zodd=" << FmtNum(res.z_odd_ohms, 2) << " Ω,  Zeven=" << FmtNum(res.z_even_ohms, 2) << " Ω\n";
            body << "单端本征阻抗 Z0 : " << FmtNum(res.z_single_ohms, 2) << " Ω\n"
                 << "信号传播速度    : " << FmtNum(1000.0 / std::max(0.1, res.delay_ps_mm), 1) << " mm/ns";

            vis.val_a = FmtNum(res.width_mm, 3) + "mm";
            vis.val_b = FmtNum(res.gap_mm, 2) + "mm";
            vis.val_c = FmtNum(in.h1_mm, 3) + "mm";
            vis.val_d = FmtNum(in.er, 2);
            vis.val_e = FmtNum(in.cu_thickness_mm, 3) + "mm";
        }
        else { heroVal = "无法收敛"; heroSub = res.error; }
    }
    else if (id == "pcb_trace_current")
    {
        calc::TraceCurrentInput in;
        in.mode        = static_cast<calc::TraceCurrentSolveMode>(m_solveModeIdx);
        in.is_internal = (m_variantIdx == 1);
        in.current_a   = readFieldBaseValue(0, 2.0);
        in.width_mm    = readFieldBaseValue(1, 0.50);
        in.copper_oz   = readFieldBaseValue(2, 1.0);
        in.temp_rise_c = readFieldBaseValue(3, 10.0);
        in.length_mm   = readFieldBaseValue(4, 50.0);
        const auto res = calc::SolvePcbTraceCurrent(in);

        vis.formula_title = "IPC-2221 铜箔载流与温升公式";
        vis.formulas = {"I = k · (ΔT^0.44) · (A_mil² ^ 0.725)", "外层 k = 0.048  |  内层 k = 0.024  (1 oz ≈ 1.378 mil)"};
        vis.sym_defs = {
            {"I",   "持续直流或有效值工作电流 (A)"},
            {"W",   "走线宽度 (mm / mil)"},
            {"Oz",  "成品铜厚 (常规外层 1 oz = 35 μm，内层 0.5 oz)"},
            {"ΔT",  "相对环境温度的允许温升 (常规取 10~20 °C)"},
        };
        vis.engineering_tip = "大电流走线建议开窗上锡或双层铺铜并打多颗过孔分流";
        vis.target_sym = (m_solveModeIdx == 0) ? "W" : "";

        if (res.ok)
        {
            if (m_solveModeIdx == 0) setFieldBaseValue(1, res.width_mm);
            else setFieldBaseValue(0, res.current_a);
            heroVal = (m_solveModeIdx == 0)
                          ? ("W ≥ " + FmtNum(res.width_mm, 3) + " mm (" + FmtNum(res.width_mil, 1) + " mil)")
                          : ("I_max = " + FmtNum(res.current_a, 2) + " A");
            heroSub = "走线压降 " + FmtNum(res.voltage_drop_mv, 1) + " mV · 损耗 " + FmtNum(res.power_loss_mw, 1) + " mW";
            body << "最小/当前线宽   : " << FmtNum(res.width_mm, 3) << " mm  (" << FmtNum(res.width_mil, 2) << " mil)\n"
                 << "载流截面积      : " << FmtNum(res.area_mil2, 1) << " mil²  |  电流密度: " << FmtNum(res.current_density_a_mm2, 1) << " A/mm²\n"
                 << "走线电阻 (含温漂): " << FmtNum(res.resistance_mohm, 2) << " mΩ (" << FmtNum(in.length_mm, 1) << " mm)\n"
                 << "直流压降 / 功耗 : ΔV=" << FmtNum(res.voltage_drop_mv, 2) << " mV  |  P=" << FmtNum(res.power_loss_mw, 2) << " mW";
            vis.val_a = FmtNum(res.width_mm, 2) + "mm (" + FmtNum(res.width_mil, 1) + "mil)";
            vis.val_b = FmtNum(res.current_a, 2) + "A";
            vis.val_c = FmtNum(in.copper_oz, 1) + " oz";
            vis.val_d = "ΔT=" + FmtNum(in.temp_rise_c, 0) + "°C · ΔV=" + FmtNum(res.voltage_drop_mv, 1) + "mV";
        }
        else { heroVal = "参数无效"; heroSub = res.error; }
    }
    else  // unit_converter
    {
        if (m_solveModeIdx == 0)
        {
            double mm = readFieldBaseValue(0, 0.254);
            if (m_lastUnitEditRow == 1)      mm = readFieldBaseValue(1, 10.0) * 0.0254;
            else if (m_lastUnitEditRow == 2) mm = readFieldBaseValue(2, 0.01) * 25.4;
            else if (m_lastUnitEditRow == 3) mm = readFieldBaseValue(3, 254.0) * 1e-3;
            else if (m_lastUnitEditRow == 4) mm = readFieldBaseValue(4, 1.0) * 0.035;
            const auto u = calc::ConvertLengthFromMm(mm);
            if (m_lastUnitEditRow != 0) setFieldBaseValue(0, u.mm);
            if (m_lastUnitEditRow != 1) setFieldBaseValue(1, u.mil);
            if (m_lastUnitEditRow != 2) setFieldBaseValue(2, u.inch);
            if (m_lastUnitEditRow != 3) setFieldBaseValue(3, u.um);
            if (m_lastUnitEditRow != 4) setFieldBaseValue(4, u.cu_oz);

            heroVal = FmtNum(u.mm, 4) + " mm  ⇄  " + FmtNum(u.mil, 2) + " mil";
            heroSub = "当前画布单位：" + std::string((m_host && !m_host->IsActivePcbMetricUnits()) ? "mil (英制)" : "mm (公制)");
            body << "毫米 (mm)  : " << FmtNum(u.mm, 4) << " mm\n"
                 << "密耳 (mil) : " << FmtNum(u.mil, 2) << " mil\n"
                 << "英寸 (in)  : " << FmtNum(u.inch, 5) << " inch\n"
                 << "微米 (μm)  : " << FmtNum(u.um, 1) << " μm\n"
                 << "铜厚 (oz)  : " << FmtNum(u.cu_oz, 3) << " oz (1 oz ≈ 35 μm)";
            vis.formula_title = "PCB 长度与铜厚换算关系";
            vis.formulas = {"1 mil = 0.0254 mm  |  1 mm = 39.3701 mil", "1 inch = 1000 mil = 25.4 mm  |  1 oz ≈ 35 μm"};
            vis.sym_defs = {{"mil", "千分之一英寸 (PCB 线宽/间距常用英制单位)"}, {"oz", "1 盎司铜平铺 1 平方英尺的厚度 (≈35 μm)"}};
            vis.val_a = FmtNum(u.mm, 3) + " mm";
            vis.val_b = FmtNum(u.mil, 2) + " mil";
            vis.val_c = FmtNum(u.um, 1) + " μm";
        }
        else if (m_solveModeIdx == 1)
        {
            const double z0 = readFieldBaseValue(3, 50.0);
            calc::RfPowerUnitResult r;
            if (m_lastUnitEditRow == 1)      r = calc::ConvertRfPowerFromMw(readFieldBaseValue(1, 100.0), z0);
            else if (m_lastUnitEditRow == 2) r = calc::ConvertRfPowerFromVrms(readFieldBaseValue(2, 2.236), z0);
            else                             r = calc::ConvertRfPowerFromDbm(readFieldBaseValue(0, 20.0), z0);
            if (m_lastUnitEditRow != 0) setFieldBaseValue(0, r.dbm);
            if (m_lastUnitEditRow != 1) setFieldBaseValue(1, r.mw);
            if (m_lastUnitEditRow != 2) setFieldBaseValue(2, r.v_rms);

            heroVal = FmtNum(r.dbm, 2) + " dBm  ⇄  " + FmtNum(r.mw, 3) + " mW";
            heroSub = "在 " + FmtNum(r.z0_ohm, 0) + " Ω 负载下：Vrms=" + FmtNum(r.v_rms, 3) + " V · Vpp=" + FmtNum(r.v_pp, 3) + " V";
            body << "对数功率   : " << FmtNum(r.dbm, 2) << " dBm\n"
                 << "线性功率   : " << FmtNum(r.mw, 3) << " mW  (" << FmtNum(r.w, 5) << " W)\n"
                 << "有效值电压 : " << FmtNum(r.v_rms, 4) << " Vrms\n"
                 << "峰峰值电压 : " << FmtNum(r.v_pp, 4) << " Vpp";
            vis.formula_title = "射频功率与电压换算关系";
            vis.formulas = {"P(dBm) = 10 · log10(P_mW)", "Vrms = √(P_W · Z0)  |  Vpp = 2√2 · Vrms"};
            vis.val_a = FmtNum(r.dbm, 1) + " dBm";
            vis.val_b = FmtNum(r.mw, 2) + " mW";
            vis.val_c = FmtNum(r.v_rms, 3) + " Vrms";
        }
        else
        {
            const double f  = readFieldBaseValue(0, 2.45e9);
            const double er = readFieldBaseValue(1, 4.2);
            const auto r = calc::ConvertFreqFromHz(f, er);
            heroVal = "λg = " + FmtNum(r.lambda_fr4_mm, 2) + " mm  (T = " + FmtTime(r.period_s) + ")";
            heroSub = "λ/4 谐振臂长 ≈ " + FmtNum(r.quarter_fr4_mm, 2) + " mm · λ/10 传输线临界长度 ≈ " + FmtNum(r.tenth_fr4_mm, 2) + " mm";
            body << "信号频率 f        : " << FmtFreq(r.freq_hz) << "\n"
                 << "信号周期 T        : " << FmtTime(r.period_s) << "\n"
                 << "自由空间波长 λ0   : " << FmtNum(r.lambda0_mm, 2) << " mm\n"
                 << "介质波导波长 λg   : " << FmtNum(r.lambda_fr4_mm, 2) << " mm (Er=" << FmtNum(er, 2) << ")\n"
                 << "四分之一波长 λg/4 : " << FmtNum(r.quarter_fr4_mm, 2) << " mm\n"
                 << "十分之一波长 λg/10: " << FmtNum(r.tenth_fr4_mm, 2) << " mm (超过须做阻抗控制)";
            vis.formula_title = "频率、周期与介质波长换算";
            vis.formulas = {"λ0 = c / f   |   λg = λ0 / √Er", "当走线长度 > λg/10 或 > tr/6 时需按高速传输线处理"};
            vis.val_a = FmtFreq(r.freq_hz);
            vis.val_b = "λg=" + FmtNum(r.lambda_fr4_mm, 1) + " mm";
            vis.val_c = "λg/4=" + FmtNum(r.quarter_fr4_mm, 1) + " mm";
        }
    }

    m_heroValLbl->SetLabel(Wx(heroVal));
    m_heroSubLbl->SetLabel(Wx(heroSub));
    m_resultBodyLbl->SetLabel(Wx(body.str()));
    const int wrapW = std::max(FromDIP(380), m_resultCard->GetClientSize().GetWidth() - FromDIP(24));
    m_heroSubLbl->Wrap(wrapW);
    m_resultBodyLbl->Wrap(wrapW);
    m_visualCanvas->SetState(vis);
    m_resultCard->Layout();
    Layout();

    m_lastSummaryPlain = "[" + ToolCatalog()[static_cast<std::size_t>(m_activeToolIdx)].name + "]\n" +
                         heroVal + "\n" + heroSub + "\n" + body.str();
}

void LIXTEEN_CALCULATOR_DIALOG::copySummaryToClipboard()
{
    if (m_lastSummaryPlain.empty()) return;
    if (wxTheClipboard->Open())
    {
        wxTheClipboard->SetData(new wxTextDataObject(Wx(m_lastSummaryPlain)));
        wxTheClipboard->Close();
        m_footerNoteLbl->SetLabel(Wx("已复制本次工程计算结果摘要到剪贴板"));
    }
}

}  // namespace lixteen::wb
