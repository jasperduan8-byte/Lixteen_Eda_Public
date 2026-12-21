#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"
#include "kicad_wb/inspectors/text_typography_controls.h"

#include <dialogs/dialog_color_picker.h>
#include <font/fontconfig.h>
#include <pgm_base.h>

#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/popupwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <unordered_set>

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{

constexpr double kMmPerPt  = 0.127;   // 10 pt == 50 mil == 1.27 mm
constexpr double kMmPerMil = 0.0254;

constexpr std::array<double, 14> kSchPtPresets = {
    6.0, 8.0, 9.0, 10.0, 11.0, 12.0, 14.0, 18.0, 24.0, 30.0, 36.0, 48.0, 60.0, 72.0
};

constexpr std::array<double, 10> kPcbMmPresets = {
    0.6, 0.8, 1.0, 1.2, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0
};

constexpr std::array<double, 10> kPcbMilPresets = {
    24.0, 32.0, 40.0, 48.0, 60.0, 80.0, 100.0, 120.0, 160.0, 200.0
};

// Exact 10x8 (80-swatch) Theme Matrix matching DIALOG_COLOR_PICKER and user reference
constexpr std::array<const char*, 80> kSwatchHex80 = {
    "#000000","#262626","#4D4D4D","#737373","#999999","#B3B3B3","#CCCCCC","#E0E0E0","#F2F2F2","#FFFFFF",
    "#990000","#FF0000","#FF9900","#FFFF00","#00FF00","#00FFFF","#4A86E8","#0000FF","#9900FF","#FF00FF",
    "#E6B8AF","#F4CCCC","#FCE5CD","#FFF2CC","#D9EAD3","#D0E0E3","#C9DAF8","#CFE2F3","#D9D2E9","#EAD1DC",
    "#DD7E6B","#EA9999","#F9CB9C","#FFE599","#B6D7A8","#A2C4C9","#A4C2F4","#9FC5E8","#B4A7D6","#D5A6BD",
    "#CC4125","#E06666","#F6B26B","#FFD966","#93C47D","#76A5AF","#6D9EEB","#6FA8DC","#8E7CC3","#C27BA0",
    "#A61C00","#CC0000","#E69138","#F1C232","#6AA84F","#45818E","#3C78D8","#3D85C6","#674EA7","#A64D79",
    "#85200C","#990000","#B45F06","#BF9000","#38761D","#134F5C","#1155CC","#0B5394","#351C75","#741B47",
    "#5B0F00","#660000","#783F04","#7F6000","#274E13","#0C343D","#1C4587","#073763","#20124D","#4C1130"
};

std::string FriendlyFontDisplay(const std::string& aCanonical)
{
    if (aCanonical.empty() || aCanonical == "Default Font" || aCanonical == "默认字体")
        return "默认字体";
    if (aCanonical == "Microsoft YaHei" || aCanonical == "Microsoft YaHei UI")
        return "微软雅黑";
    if (aCanonical == "SimSun" || aCanonical == "NSimSun")
        return "宋体 (SimSun)";
    if (aCanonical == "SimHei")
        return "黑体 (SimHei)";
    if (aCanonical == "KaiTi")
        return "楷体 (KaiTi)";
    if (aCanonical == "FangSong")
        return "仿宋";
    if (aCanonical == "KiCad Font")
        return "经典矢量工程字体";
    return aCanonical;
}

const std::vector<std::string>& GetCachedSystemFonts()
{
    static std::vector<std::string> s_fonts;
    static bool                     s_loaded = false;
    if (!s_loaded)
    {
        s_loaded = true;
        if (fontconfig::FONTCONFIG* fc = Fontconfig())
        {
            std::string lang = "zh";
            if (PGM_BASE* pgm = &Pgm())
            {
                const std::string tag = pgm->GetLanguageTag().ToStdString();
                if (!tag.empty()) lang = tag;
            }
            fc->ListFonts(s_fonts, lang);
            std::sort(s_fonts.begin(), s_fonts.end());
            s_fonts.erase(std::unique(s_fonts.begin(), s_fonts.end()), s_fonts.end());
        }
    }
    return s_fonts;
}

std::string FormatCompactDouble(double aVal, int aMaxDecimals = 2)
{
    char buf[48]{};
    if (aMaxDecimals <= 1)
        std::snprintf(buf, sizeof(buf), "%.1f", aVal);
    else
        std::snprintf(buf, sizeof(buf), "%.2f", aVal);
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

bool EqualsFontName(const std::string& aA, const std::string& aB)
{
    if (aA == aB) return true;
    const bool aDef = aA.empty() || aA == "Default Font" || aA == "默认字体";
    const bool bDef = aB.empty() || aB == "Default Font" || aB == "默认字体";
    return aDef && bDef;
}

// Inline 10x8 Preset Color Swatch Popover
class InlineColorSwatchPopover final : public wxPopupTransientWindow
{
public:
    InlineColorSwatchPopover(wxWindow*                        aParent,
                             bool                             aDark,
                             const std::string&               aCurHex,
                             const wxColour&                  aEffectiveCol,
                             std::function<void(std::string)> aOnPickHex,
                             std::function<void()>            aOnResetDefault)
        : wxPopupTransientWindow(aParent, wxBORDER_NONE | wxPU_CONTAINS_CONTROLS)
        , m_dark(aDark)
        , m_curHex(aCurHex)
        , m_effectiveCol(aEffectiveCol)
        , m_onPickHex(std::move(aOnPickHex))
        , m_onResetDefault(std::move(aOnResetDefault))
    {
        SetName(wxS("LixteenSkipTheme"));
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        SetBackgroundColour(pal.surfaceBg);

        auto* shell = new MacCardPanel(this, 10);
        shell->SetCardColours(pal.surfaceBg, pal.hairline);
        auto* root = new wxBoxSizer(wxVERTICAL);

        auto* titleLbl = new wxStaticText(shell, wxID_ANY, wxString::FromUTF8("常用预设色板（单击即用）"));
        titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
        titleLbl->SetForegroundColour(pal.textSecondary);
        titleLbl->SetBackgroundColour(pal.surfaceBg);
        root->Add(titleLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        // 10x8 painted swatch grid
        m_gridPanel = new wxPanel(shell, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_gridPanel->SetBackgroundStyle(wxBG_STYLE_PAINT);
        m_gridPanel->SetCursor(wxCursor(wxCURSOR_HAND));
        const int cell = FromDIP(19);
        const int gap  = FromDIP(3);
        const int gw   = 10 * cell + 9 * gap;
        const int gh   = 8 * cell + 7 * gap;
        m_gridPanel->SetMinSize(wxSize(gw, gh));
        m_gridPanel->SetMaxSize(wxSize(gw, gh));

        m_gridPanel->Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        m_gridPanel->Bind(wxEVT_PAINT, [this, cell, gap](wxPaintEvent&) {
            wxAutoBufferedPaintDC dc(m_gridPanel);
            const MacThemePalette p = GetMacPalette(LixteenGetActiveThemeMode());
            dc.SetBrush(wxBrush(p.surfaceBg));
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.DrawRectangle(wxRect(wxPoint(0, 0), m_gridPanel->GetClientSize()));

            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            for (int idx = 0; idx < 80; ++idx)
            {
                const int r = idx / 10;
                const int c = idx % 10;
                const int x = c * (cell + gap);
                const int y = r * (cell + gap);
                const wxColour sw = ParseHexToWxColour(kSwatchHex80[idx], *wxBLACK);
                const bool isCur  = !m_curHex.empty() && (m_curHex == kSwatchHex80[idx]);
                const bool isHov  = (idx == m_hoverIdx);

                gc->SetBrush(wxBrush(sw));
                gc->SetPen(wxPen(isCur || isHov ? p.accent : wxColour(0, 0, 0, m_dark ? 120 : 55),
                                 isCur ? 2.0 : (isHov ? 1.5 : 0.8)));
                gc->DrawRoundedRectangle(x + 0.5, y + 0.5, cell - 1.0, cell - 1.0, FromDIP(3));
            }
        });

        auto hitTest = [cell, gap](const wxPoint& pt) -> int {
            const int step = cell + gap;
            const int c = pt.x / step;
            const int r = pt.y / step;
            if (c < 0 || c >= 10 || r < 0 || r >= 8) return -1;
            if ((pt.x % step) >= cell || (pt.y % step) >= cell) return -1;
            return r * 10 + c;
        };

        m_gridPanel->Bind(wxEVT_MOTION, [this, hitTest](wxMouseEvent& aEvt) {
            const int h = hitTest(aEvt.GetPosition());
            if (h != m_hoverIdx)
            {
                m_hoverIdx = h;
                m_gridPanel->Refresh(false);
            }
        });
        m_gridPanel->Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
            if (m_hoverIdx != -1)
            {
                m_hoverIdx = -1;
                m_gridPanel->Refresh(false);
            }
        });
        m_gridPanel->Bind(wxEVT_LEFT_DOWN, [this, hitTest](wxMouseEvent& aEvt) {
            const int h = hitTest(aEvt.GetPosition());
            if (h >= 0 && h < 80)
            {
                const std::string chosen = kSwatchHex80[h];
                auto cb = m_onPickHex;
                Dismiss();
                if (cb) cb(chosen);
            }
        });

        root->Add(m_gridPanel, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        // Footer buttons
        auto* ftRow = new wxBoxSizer(wxHORIZONTAL);
        auto* defBtn = new MacToolbarButton(shell, wxID_ANY, wxString::FromUTF8("跟随主题默认"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        defBtn->SetUseParentBg(true);
        defBtn->SetMinHeightDip(24);
        defBtn->ApplyTheme(m_dark);
        defBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            auto cb = m_onResetDefault;
            Dismiss();
            if (cb) cb();
        });

        auto* customBtn = new MacToolbarButton(shell, wxID_ANY, wxString::FromUTF8("自定义颜色..."),
                                               MacIconId::None, MacButtonVariant::Capsule);
        customBtn->SetUseParentBg(true);
        customBtn->SetMinHeightDip(24);
        customBtn->ApplyTheme(m_dark);
        customBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            wxWindow* ownerWin = GetParent();
            wxColour  initCol  = m_effectiveCol;
            auto      cb       = m_onPickHex;
            Dismiss();
            if (!ownerWin) return;
            const KIGFX::COLOR4D c4(initCol.Red() / 255.0, initCol.Green() / 255.0,
                                    initCol.Blue() / 255.0, 1.0);
            DIALOG_COLOR_PICKER dlg(ownerWin, c4, false);
            if (dlg.ShowModal() == wxID_OK)
            {
                const KIGFX::COLOR4D picked = dlg.GetColor();
                if (picked != KIGFX::COLOR4D::UNSPECIFIED && picked.a > 0.001)
                {
                    const wxColour wc(
                        static_cast<unsigned char>(std::clamp(std::lround(picked.r * 255.0), 0L, 255L)),
                        static_cast<unsigned char>(std::clamp(std::lround(picked.g * 255.0), 0L, 255L)),
                        static_cast<unsigned char>(std::clamp(std::lround(picked.b * 255.0), 0L, 255L)));
                    if (cb) cb(WxColourToHex(wc));
                }
            }
        });

        ftRow->Add(defBtn, 1, wxRIGHT, FromDIP(6));
        ftRow->Add(customBtn, 1);
        root->Add(ftRow, 0, wxEXPAND | wxALL, FromDIP(10));

        shell->SetSizer(root);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(shell, 1, wxEXPAND);
        SetSizerAndFit(outer);
    }

private:
    bool                             m_dark     = false;
    int                              m_hoverIdx = -1;
    std::string                      m_curHex;
    wxColour                         m_effectiveCol;
    wxPanel*                         m_gridPanel = nullptr;
    std::function<void(std::string)> m_onPickHex;
    std::function<void()>            m_onResetDefault;
};

}  // namespace

// ============================================================================
// Shared Helpers & Controls Implementation
// ============================================================================

std::string FormatAlignLabelZh(int aHJust, int aVJust)
{
    const int h = (aHJust < 0) ? -1 : (aHJust > 0 ? 1 : 0);
    const int v = (aVJust < 0) ? -1 : (aVJust > 0 ? 1 : 0);
    if (v < 0) return (h < 0) ? "左上" : (h > 0 ? "右上" : "正上");
    if (v > 0) return (h < 0) ? "左下" : (h > 0 ? "右下" : "正下");
    return (h < 0) ? "左中" : (h > 0 ? "右中" : "居中");
}

wxColour ParseHexToWxColour(const std::string& aHex, const wxColour& aFallback)
{
    if (aHex.size() == 7 && aHex[0] == '#')
    {
        unsigned int rgb = 0;
        if (std::sscanf(aHex.c_str() + 1, "%x", &rgb) == 1)
        {
            return wxColour((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
        }
    }
    return aFallback;
}

std::string WxColourToHex(const wxColour& aCol)
{
    if (!aCol.IsOk()) return {};
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X",
                  static_cast<int>(aCol.Red()),
                  static_cast<int>(aCol.Green()),
                  static_cast<int>(aCol.Blue()));
    return std::string(buf);
}

// ---- FontPickerButton ----

FontPickerButton::FontPickerButton(wxWindow*                        aParent,
                                   bool                             aDark,
                                   std::function<void(std::string)> aOnFontChanged,
                                   int                              aHeightDip)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    , m_dark(aDark)
    , m_heightDip(aHeightDip)
    , m_onChanged(std::move(aOnFontChanged))
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    const int h = FromDIP(LixteenScaleUiDip(m_heightDip));
    SetMinSize(wxSize(FromDIP(64), h));
    SetMaxSize(wxSize(-1, h));

    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_PAINT, &FontPickerButton::onPaint, this);
    Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) { openMenu(); });
}

void FontPickerButton::SetFontName(const std::string& aCanonicalName)
{
    const std::string norm = (aCanonicalName == "Default Font" || aCanonicalName == "默认字体")
                                 ? std::string()
                                 : aCanonicalName;
    if (m_canonical != norm)
    {
        m_canonical = norm;
        Refresh(false);
    }
}

void FontPickerButton::ApplyTheme(bool aDark)
{
    m_dark = aDark;
    const int h = FromDIP(LixteenScaleUiDip(m_heightDip));
    SetMinSize(wxSize(FromDIP(64), h));
    SetMaxSize(wxSize(-1, h));
    Refresh(false);
}

void FontPickerButton::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC        dc(this);
    const wxSize                 sz = GetClientSize();
    const SequoiaInspectorColors c  = GetSequoiaInspectorColors();

    dc.SetBrush(wxBrush(c.cardBg));
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
    if (sz.x <= 8 || sz.y <= 8) return;

    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetBrush(wxBrush(c.inputBg));
            gc->SetPen(wxPen(m_hovered ? c.softBlueBorder : c.inputBorder, 1.0));
            gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(6));

            // Down caret
            const double cx = sz.x - FromDIP(11);
            const double cy = sz.y * 0.5;
            const double d  = FromDIP(3);
            gc->SetPen(wxPen(c.textSecondary, 1.3));
            wxGraphicsPath p = gc->CreatePath();
            p.MoveToPoint(cx - d, cy - d * 0.45);
            p.AddLineToPoint(cx, cy + d * 0.55);
            p.AddLineToPoint(cx + d, cy - d * 0.45);
            gc->StrokePath(p);
        }
    }

    const wxString label = wxString::FromUTF8(FriendlyFontDisplay(m_canonical));
    dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
    dc.SetTextForeground(c.textPrimary);
    dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
    const int padL = FromDIP(8);
    const int maxW = std::max(FromDIP(20), sz.x - padL - FromDIP(18));
    const wxString drawTxt = wxControl::Ellipsize(label, dc, wxELLIPSIZE_END, maxW);
    int tw = 0, th = 0;
    dc.GetTextExtent(drawTxt, &tw, &th);
    dc.DrawText(drawTxt, padL, (sz.y - th) / 2);
}

void FontPickerButton::openMenu()
{
    std::vector<LixteenMenuEntry> items;

    auto addHeader = [&](const char* aTxt) {
        LixteenMenuEntry e;
        e.kind  = LixteenMenuEntry::Kind::SectionHeader;
        e.label = wxString::FromUTF8(aTxt);
        items.push_back(std::move(e));
    };
    auto addSep = [&]() {
        LixteenMenuEntry e;
        e.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(e));
    };
    auto addFont = [&](const std::string& aCanonical, const char* aDisp, const char* aHint) {
        LixteenMenuEntry e;
        e.kind         = LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(aDisp);
        e.shortcutHint = wxString::FromUTF8(aHint);
        e.checkable    = true;
        e.radio        = true;
        e.checked      = EqualsFontName(m_canonical, aCanonical);
        e.action       = [this, aCanonical]() {
            SetFontName(aCanonical);
            if (m_onChanged) m_onChanged(aCanonical);
        };
        items.push_back(std::move(e));
    };

    addHeader("软件默认与中英常用字体");
    addFont("", "默认字体", "Times New Roman · 中文回退 Sarasa UI SC");
    addFont("Microsoft YaHei", "微软雅黑 (Microsoft YaHei)", "中英无衬线");
    addFont("SimSun", "宋体 (SimSun)", "中英衬线");
    addFont("SimHei", "黑体 (SimHei)", "中英粗黑");
    addFont("KaiTi", "楷体 (KaiTi)", "中英楷书");
    addSep();

    addHeader("西文工程字体（中文自动回退）");
    addFont("Times New Roman", "Times New Roman", "中文自动补全");
    addFont("Arial", "Arial", "中文自动补全");
    addFont("Segoe UI", "Segoe UI", "中文自动补全");
    addFont("Consolas", "Consolas", "等宽 · 中文补全");
    addFont("Calibri", "Calibri", "中文自动补全");

    const auto& sysFonts = GetCachedSystemFonts();
    if (!sysFonts.empty())
    {
        static const std::unordered_set<std::string> kCurated = {
            "Microsoft YaHei", "SimSun", "SimHei", "KaiTi",
            "Times New Roman", "Arial", "Segoe UI", "Consolas", "Calibri", "KiCad Font"
        };
        LixteenMenuEntry sub;
        sub.kind  = LixteenMenuEntry::Kind::Submenu;
        sub.label = wxString::FromUTF8("更多本机已安装字体");
        sub.shortcutHint = wxString::Format(wxString::FromUTF8("%zu 项"), sysFonts.size());
        int added = 0;
        for (const auto& fn : sysFonts)
        {
            if (fn.empty() || kCurated.count(fn) > 0) continue;
            LixteenMenuEntry ce;
            ce.kind      = LixteenMenuEntry::Kind::Action;
            ce.label     = wxString::FromUTF8(fn);
            ce.checkable = true;
            ce.radio     = true;
            ce.checked   = EqualsFontName(m_canonical, fn);
            ce.action    = [this, fn]() {
                SetFontName(fn);
                if (m_onChanged) m_onChanged(fn);
            };
            sub.children.push_back(std::move(ce));
            if (++added >= 60) break;
        }
        if (!sub.children.empty())
        {
            addSep();
            items.push_back(std::move(sub));
        }
    }

    addSep();
    addFont("KiCad Font", "经典矢量工程字体", "单线描边");

    ShowLixteenPopupMenu(this, items, wxPoint(0, GetSize().y + FromDIP(2)));
}

// ---- PresetFontSizeCombo ----

PresetFontSizeCombo::PresetFontSizeCombo(wxWindow*                   aParent,
                                         bool                        aDark,
                                         Mode                        aMode,
                                         std::function<void(double)> aOnSizeMmChanged,
                                         int                         aHeightDip)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    , m_dark(aDark)
    , m_mode(aMode)
    , m_heightDip(aHeightDip)
    , m_onChanged(std::move(aOnSizeMmChanged))
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);

    const int h = FromDIP(LixteenScaleUiDip(m_heightDip));
    SetMinSize(wxSize(FromDIP(72), h));
    SetMaxSize(wxSize(-1, h));

    auto* row = new wxBoxSizer(wxHORIZONTAL);

    m_input = new wxTextCtrl(this, wxID_ANY, wxS("10"), wxDefaultPosition, wxDefaultSize,
                             wxTE_PROCESS_ENTER | wxBORDER_NONE);
    m_input->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
    m_input->SetToolTip(wxString::FromUTF8(
        m_mode == Mode::SchematicPt
            ? "直接输入字号（如 10 / 14 / 65mil / 2mm），或点击右侧箭头快速选档"
            : "直接输入字高（如 1.0 / 40mil），或点击右侧箭头快速选档"));
    m_input->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { commitTypedValue(); });
    m_input->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& aEvt) {
        commitTypedValue();
        aEvt.Skip();
    });

    m_dropBtn = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(22), h - FromDIP(2)), wxNO_BORDER);
    m_dropBtn->SetBackgroundStyle(wxBG_STYLE_PAINT);
    m_dropBtn->SetCursor(wxCursor(wxCURSOR_HAND));
    m_dropBtn->SetToolTip(wxString::FromUTF8("展开常用字号预设"));
    m_dropBtn->Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    m_dropBtn->Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_btnHover = true; m_dropBtn->Refresh(false); });
    m_dropBtn->Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_btnHover = false; m_dropBtn->Refresh(false); });
    m_dropBtn->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) { openPresetMenu(); });
    m_dropBtn->Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
        wxAutoBufferedPaintDC        dc(m_dropBtn);
        const wxSize                 sz = m_dropBtn->GetClientSize();
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();
        const MacThemePalette        p  = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBrush(wxBrush(m_btnHover ? p.btnHoverBg : c.inputBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetPen(wxPen(c.inputBorder, 1.0));
            gc->StrokeLine(0.5, FromDIP(3), 0.5, sz.y - FromDIP(3));

            const double cx = sz.x * 0.5;
            const double cy = sz.y * 0.5;
            const double d  = FromDIP(3);
            gc->SetPen(wxPen(c.textSecondary, 1.3));
            wxGraphicsPath path = gc->CreatePath();
            path.MoveToPoint(cx - d, cy - d * 0.45);
            path.AddLineToPoint(cx, cy + d * 0.55);
            path.AddLineToPoint(cx + d, cy - d * 0.45);
            gc->StrokePath(path);
        }
    });

    row->Add(m_input, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
    row->Add(m_dropBtn, 0, wxEXPAND | wxTOP | wxBOTTOM | wxRIGHT, FromDIP(1));
    SetSizer(row);

    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_PAINT, &PresetFontSizeCombo::onPaint, this);
    ApplyTheme(aDark);
}

void PresetFontSizeCombo::SetSizeMm(double aSizeMm, bool aImperialUnits)
{
    m_sizeMm   = std::clamp(aSizeMm, 0.25, 40.0);
    m_imperial = aImperialUnits;
    syncInputText();
}

void PresetFontSizeCombo::syncInputText()
{
    if (!m_input || wxWindow::FindFocus() == m_input)
        return;
    m_syncing = true;
    std::string disp;
    if (m_mode == Mode::SchematicPt)
    {
        const double pt = m_sizeMm / kMmPerPt;
        disp = FormatCompactDouble(pt, 1);
    }
    else
    {
        disp = m_imperial ? FormatCompactDouble(m_sizeMm / kMmPerMil, 1)
                          : FormatCompactDouble(m_sizeMm, 2);
    }
    const wxString wv = wxString::FromUTF8(disp);
    if (m_input->GetValue() != wv)
        m_input->ChangeValue(wv);
    m_syncing = false;
}

void PresetFontSizeCombo::commitTypedValue()
{
    if (m_syncing || !m_input) return;
    std::string raw = SafeUtf8(m_input->GetValue());
    std::string low = raw;
    std::transform(low.begin(), low.end(), low.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    double val = 0.0;
    if (!ParseDoubleFlexible(low, val) || val <= 0.0)
    {
        syncInputText();
        return;
    }

    double newMm = m_sizeMm;
    if (low.find("mm") != std::string::npos)
        newMm = val;
    else if (low.find("mil") != std::string::npos)
        newMm = val * kMmPerMil;
    else if (low.find("pt") != std::string::npos || m_mode == Mode::SchematicPt)
        newMm = val * kMmPerPt;
    else
        newMm = m_imperial ? (val * kMmPerMil) : val;

    newMm = std::clamp(newMm, 0.3, 40.0);
    if (std::abs(newMm - m_sizeMm) > 0.002)
    {
        m_sizeMm = newMm;
        if (m_onChanged) m_onChanged(m_sizeMm);
    }
    syncInputText();
}

void PresetFontSizeCombo::StepSize(int aDelta)
{
    if (aDelta == 0) return;
    double targetMm = m_sizeMm;
    if (m_mode == Mode::SchematicPt)
    {
        const double curPt = m_sizeMm / kMmPerPt;
        if (aDelta > 0)
        {
            for (double p : kSchPtPresets)
            {
                if (p > curPt + 0.15) { targetMm = p * kMmPerPt; break; }
            }
        }
        else
        {
            for (auto it = kSchPtPresets.rbegin(); it != kSchPtPresets.rend(); ++it)
            {
                if (*it < curPt - 0.15) { targetMm = (*it) * kMmPerPt; break; }
            }
        }
    }
    else
    {
        const double curVal = m_imperial ? (m_sizeMm / kMmPerMil) : m_sizeMm;
        const auto&  arr    = m_imperial ? kPcbMilPresets : kPcbMmPresets;
        const double eps    = m_imperial ? 0.5 : 0.02;
        if (aDelta > 0)
        {
            for (double v : arr)
            {
                if (v > curVal + eps) { targetMm = m_imperial ? (v * kMmPerMil) : v; break; }
            }
        }
        else
        {
            for (auto it = arr.rbegin(); it != arr.rend(); ++it)
            {
                if (*it < curVal - eps) { targetMm = m_imperial ? ((*it) * kMmPerMil) : (*it); break; }
            }
        }
    }

    if (std::abs(targetMm - m_sizeMm) > 0.002)
    {
        m_sizeMm = targetMm;
        syncInputText();
        if (m_onChanged) m_onChanged(m_sizeMm);
    }
}

void PresetFontSizeCombo::openPresetMenu()
{
    std::vector<LixteenMenuEntry> items;
    if (m_mode == Mode::SchematicPt)
    {
        const double curPt = m_sizeMm / kMmPerPt;
        for (double pt : kSchPtPresets)
        {
            const double mm  = pt * kMmPerPt;
            const int    mil = static_cast<int>(std::lround(pt * 5.0));
            const bool   isDef = (std::abs(pt - 10.0) < 0.01);
            std::string  hint = m_imperial
                                    ? (std::to_string(mil) + " mil" + (isDef ? " (默认)" : ""))
                                    : (FormatCompactDouble(mm, 2) + " mm" + (isDef ? " (默认)" : ""));
            LixteenMenuEntry e;
            e.kind         = LixteenMenuEntry::Kind::Action;
            e.label        = wxString::Format(wxS("%d pt"), static_cast<int>(pt));
            e.shortcutHint = wxString::FromUTF8(hint);
            e.checkable    = true;
            e.radio        = true;
            e.checked      = (std::abs(curPt - pt) < 0.2);
            e.action       = [this, mm]() {
                m_sizeMm = mm;
                syncInputText();
                if (m_onChanged) m_onChanged(m_sizeMm);
            };
            items.push_back(std::move(e));
        }
    }
    else
    {
        for (size_t i = 0; i < kPcbMmPresets.size(); ++i)
        {
            const double mm   = m_imperial ? (kPcbMilPresets[i] * kMmPerMil) : kPcbMmPresets[i];
            const bool   isDef = (i == 2);  // 1.0 mm / 40 mil
            std::string  lbl  = m_imperial
                                    ? (FormatCompactDouble(kPcbMilPresets[i], 0) + " mil")
                                    : (FormatCompactDouble(kPcbMmPresets[i], 1) + " mm");
            std::string  hint = m_imperial
                                    ? (FormatCompactDouble(mm, 2) + " mm" + (isDef ? " (默认)" : ""))
                                    : (std::to_string(static_cast<int>(std::lround(mm / kMmPerMil))) + " mil" + (isDef ? " (默认)" : ""));
            LixteenMenuEntry e;
            e.kind         = LixteenMenuEntry::Kind::Action;
            e.label        = wxString::FromUTF8(lbl);
            e.shortcutHint = wxString::FromUTF8(hint);
            e.checkable    = true;
            e.radio        = true;
            e.checked      = (std::abs(m_sizeMm - mm) < 0.04);
            e.action       = [this, mm]() {
                m_sizeMm = mm;
                syncInputText();
                if (m_onChanged) m_onChanged(m_sizeMm);
            };
            items.push_back(std::move(e));
        }
    }
    ShowLixteenPopupMenu(this, items, wxPoint(0, GetSize().y + FromDIP(2)));
}

void PresetFontSizeCombo::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC        dc(this);
    const wxSize                 sz = GetClientSize();
    const SequoiaInspectorColors c  = GetSequoiaInspectorColors();
    dc.SetBrush(wxBrush(c.cardBg));
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
    if (sz.x <= 6 || sz.y <= 6) return;

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (gc)
    {
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        gc->SetBrush(wxBrush(c.inputBg));
        gc->SetPen(wxPen(c.inputBorder, 1.0));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(6));
    }
}

void PresetFontSizeCombo::ApplyTheme(bool aDark)
{
    m_dark = aDark;
    const SequoiaInspectorColors c = GetSequoiaInspectorColors();
    const int h = FromDIP(LixteenScaleUiDip(m_heightDip));
    SetMinSize(wxSize(FromDIP(72), h));
    SetMaxSize(wxSize(-1, h));
    if (m_input)
    {
        m_input->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        m_input->SetBackgroundColour(c.inputBg);
        m_input->SetForegroundColour(c.textPrimary);
    }
    if (m_dropBtn)
    {
        m_dropBtn->SetMinSize(wxSize(FromDIP(22), h - FromDIP(2)));
        m_dropBtn->Refresh(false);
    }
    Refresh(false);
}

// ---- InlineColorSwatchButton ----

InlineColorSwatchButton::InlineColorSwatchButton(wxWindow*                        aParent,
                                                 bool                             aDark,
                                                 std::function<void(std::string)> aOnPickHex,
                                                 std::function<void()>            aOnResetDefault,
                                                 int                              aHeightDip)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    , m_dark(aDark)
    , m_heightDip(aHeightDip)
    , m_onPickHex(std::move(aOnPickHex))
    , m_onResetDefault(std::move(aOnResetDefault))
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    const int h = FromDIP(LixteenScaleUiDip(m_heightDip));
    const int w = FromDIP(LixteenScaleUiDip(30));
    SetMinSize(wxSize(w, h));
    SetMaxSize(wxSize(w, h));
    SetToolTip(wxString::FromUTF8("点击快速选择常用预设颜色（10×8 色板）"));

    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_PAINT, &InlineColorSwatchButton::onPaint, this);
    Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) { openSwatchPopover(); });
}

void InlineColorSwatchButton::SetColorState(const std::string& aCustomHex,
                                            const std::string& aDefaultEffectiveHex)
{
    m_customHex  = aCustomHex;
    m_defaultHex = aDefaultEffectiveHex.empty() ? std::string("#0F3D7A") : aDefaultEffectiveHex;
    const std::string eff = m_customHex.empty() ? m_defaultHex : m_customHex;
    m_displayCol = ParseHexToWxColour(eff, wxColour(15, 61, 122));
    Refresh(false);
}

void InlineColorSwatchButton::ApplyTheme(bool aDark)
{
    m_dark = aDark;
    const int h = FromDIP(LixteenScaleUiDip(m_heightDip));
    const int w = FromDIP(LixteenScaleUiDip(30));
    SetMinSize(wxSize(w, h));
    SetMaxSize(wxSize(w, h));
    Refresh(false);
}

void InlineColorSwatchButton::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC        dc(this);
    const wxSize                 sz = GetClientSize();
    const SequoiaInspectorColors c  = GetSequoiaInspectorColors();

    dc.SetBrush(wxBrush(c.cardBg));
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
    if (sz.x <= 8 || sz.y <= 8) return;

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    gc->SetBrush(wxBrush(c.inputBg));
    gc->SetPen(wxPen(m_hovered ? c.softBlueBorder : c.inputBorder, 1.0));
    gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(6));

    const int pad = FromDIP(4);
    gc->SetBrush(wxBrush(m_displayCol));
    gc->SetPen(wxPen(wxColour(0, 0, 0, c.dark ? 110 : 45), 0.8));
    gc->DrawRoundedRectangle(pad, pad, sz.x - pad * 2, sz.y - pad * 2, FromDIP(4));
}

void InlineColorSwatchButton::openSwatchPopover()
{
    auto* pop = new InlineColorSwatchPopover(
        this, m_dark, m_customHex, m_displayCol,
        [this](const std::string& aHex) {
            SetColorState(aHex, m_defaultHex);
            if (m_onPickHex) m_onPickHex(aHex);
        },
        [this]() {
            SetColorState("", m_defaultHex);
            if (m_onResetDefault) m_onResetDefault();
        });

    const wxPoint scr = ClientToScreen(wxPoint(0, GetSize().y + FromDIP(3)));
    const wxSize  psz = pop->GetSize();
    int px = scr.x + GetSize().x - psz.x;  // right-align to swatch button
    if (px < 8) px = 8;
    pop->Position(wxPoint(px, scr.y), wxSize(0, 0));
    pop->Popup();
}

// ---- TextJustifyMatrix3x3 ----

TextJustifyMatrix3x3::TextJustifyMatrix3x3(wxWindow*                     aParent,
                                           bool                          aDark,
                                           std::function<void(int, int)> aOnPick)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    , m_dark(aDark)
    , m_onPick(std::move(aOnPick))
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    SetMinSize(FromDIP(wxSize(90, 74)));
    SetMaxSize(FromDIP(wxSize(96, 78)));
    SetToolTip(wxString::FromUTF8("3×3 九宫格对齐（左/中/右 × 上/中/下）"));

    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_PAINT, &TextJustifyMatrix3x3::onPaint, this);
    Bind(wxEVT_MOTION, [this](wxMouseEvent& aEvt) {
        const wxSize sz = GetClientSize();
        const int    c  = std::clamp(aEvt.GetX() * 3 / std::max(1, sz.x), 0, 2);
        const int    r  = std::clamp(aEvt.GetY() * 3 / std::max(1, sz.y), 0, 2);
        if (c != m_hoverCol || r != m_hoverRow)
        {
            m_hoverCol = c;
            m_hoverRow = r;
            Refresh(false);
        }
    });
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
        m_hoverCol = -1;
        m_hoverRow = -1;
        Refresh(false);
    });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt) {
        const wxSize sz = GetClientSize();
        const int    c  = std::clamp(aEvt.GetX() * 3 / std::max(1, sz.x), 0, 2);
        const int    r  = std::clamp(aEvt.GetY() * 3 / std::max(1, sz.y), 0, 2);
        m_hJust = c - 1;
        m_vJust = r - 1;
        Refresh(false);
        if (m_onPick) m_onPick(m_hJust, m_vJust);
    });
}

void TextJustifyMatrix3x3::SetJustify(int aHJust, int aVJust)
{
    const int nh = (aHJust < 0) ? -1 : (aHJust > 0 ? 1 : 0);
    const int nv = (aVJust < 0) ? -1 : (aVJust > 0 ? 1 : 0);
    if (nh != m_hJust || nv != m_vJust)
    {
        m_hJust = nh;
        m_vJust = nv;
        Refresh(false);
    }
}

void TextJustifyMatrix3x3::ApplyTheme(bool aDark)
{
    m_dark = aDark;
    Refresh(false);
}

void TextJustifyMatrix3x3::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC        dc(this);
    const wxSize                 sz  = GetClientSize();
    const SequoiaInspectorColors sc  = GetSequoiaInspectorColors();
    const MacThemePalette        pal = GetMacPalette(LixteenGetActiveThemeMode());
    dc.SetBrush(wxBrush(sc.cardBg));
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    gc->SetBrush(wxBrush(sc.inputBg));
    gc->SetPen(wxPen(sc.inputBorder, 1.0));
    gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

    const double cellW = static_cast<double>(sz.x) / 3.0;
    const double cellH = static_cast<double>(sz.y) / 3.0;

    static const char* kGlyphs[3][3] = {
        {"\xE2\x86\x96", "\xE2\x86\x91", "\xE2\x86\x97"},
        {"\xE2\x86\x90", "\xE2\x97\x8F", "\xE2\x86\x92"},
        {"\xE2\x86\x99", "\xE2\x86\x93", "\xE2\x86\x98"},
    };

    wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5);

    for (int r = 0; r < 3; ++r)
    {
        for (int c = 0; c < 3; ++c)
        {
            const bool   active  = (c - 1 == m_hJust && r - 1 == m_vJust);
            const bool   hovered = (c == m_hoverCol && r == m_hoverRow);
            const double x0 = c * cellW + FromDIP(2);
            const double y0 = r * cellH + FromDIP(2);
            const double w  = cellW - FromDIP(4);
            const double h  = cellH - FromDIP(4);

            if (active)
            {
                gc->SetBrush(wxBrush(pal.accent));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(x0, y0, w, h, FromDIP(5));
            }
            else if (hovered)
            {
                gc->SetBrush(wxBrush(pal.btnHoverBg));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(x0, y0, w, h, FromDIP(5));
            }

            gc->SetFont(f, active ? wxColour(255, 255, 255) : sc.textPrimary);
            const wxString g = wxString::FromUTF8(kGlyphs[r][c]);
            double tw = 0.0, th = 0.0;
            gc->GetTextExtent(g, &tw, &th);
            gc->DrawText(g, c * cellW + (cellW - tw) * 0.5, r * cellH + (cellH - th) * 0.5);
        }
    }
}

// ============================================================================
// LIXTEEN_SCH_TEXT_INSPECTOR_PANEL Implementation
// ============================================================================

namespace
{

class SchTextInspectorPanelImpl final : public LIXTEEN_SCH_TEXT_INSPECTOR_PANEL
{
public:
    SchTextInspectorPanelImpl(wxWindow*                 aParent,
                              LIXTEEN_WORKBENCH_HOST*   aHost,
                              KIWAY_PLAYER*             aOwnerPlayer,
                              std::function<void(bool)> aOnWantNative)
        : LIXTEEN_SCH_TEXT_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                           wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : false)
        , m_onWantNative(std::move(aOnWantNative))
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header + Subtab ("文本属性 | 全部属性")
        m_headerPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* hdrSz   = new wxBoxSizer(wxVERTICAL);

        m_seqHeader = new SequoiaInspectorHeader(m_headerPanel, "文本属性", "SCH_TEXT");
        hdrSz->Add(m_seqHeader, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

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
        hdrSz->Add(m_tabSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(6));
        m_headerPanel->SetSizer(hdrSz);
        root->Add(m_headerPanel, 0, wxEXPAND);

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        m_scroll->SetScrollRate(0, FromDIP(14));
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        auto addCard = [&](const char* aTitle, bool aExpanded, wxBoxSizer*& outInner,
                           wxStaticText** outRightTag = nullptr) -> MacCardPanel* {
            auto* card = new MacCardPanel(m_scroll, 10);
            auto* hdr  = new InspectorSectionHeader(
                m_scroll, aTitle, m_dark, aExpanded,
                [this, card](bool aExp) {
                    ToggleInspectorSectionSmooth(m_scroll, this, card, aExp);
                },
                !m_secHeaders.empty());
            sSz->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
            sSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(3));
            if (!aExpanded) card->Hide();
            m_secHeaders.push_back(hdr);
            m_cards.push_back(card);

            auto* outer = new wxBoxSizer(wxVERTICAL);
            outInner    = new wxBoxSizer(wxVERTICAL);
            if (outRightTag)
            {
                auto* metaRow = new wxBoxSizer(wxHORIZONTAL);
                metaRow->AddStretchSpacer(1);
                auto* rt = new wxStaticText(card, wxID_ANY, wxEmptyString);
                rt->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.2));
                *outRightTag = rt;
                m_metaTags.push_back(rt);
                metaRow->Add(rt, 0, wxALIGN_CENTER_VERTICAL);
                outInner->Add(metaRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
            }
            outer->Add(outInner, 1, wxEXPAND | wxALL, FromDIP(9));
            card->SetSizer(outer);
            return card;
        };

        // ---- Card 1: 文本内容 (Text) ----
        wxBoxSizer* txtSz = nullptr;
        auto* txtCard = addCard("文本内容 (Text)", true, txtSz);

        m_textCtrl = new wxTextCtrl(txtCard, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                    FromDIP(wxSize(-1, 56)), wxTE_MULTILINE | wxTE_RICH2 | wxTE_PROCESS_ENTER | wxBORDER_NONE);
        LixteenSetWindowFontRole(m_textCtrl, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
        m_textCtrl->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& aEvt) {
            commitTextIfChanged();
            aEvt.Skip();
        });
        m_textCtrl->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
            const int kc = aEvt.GetKeyCode();
            if ((kc == WXK_RETURN || kc == WXK_NUMPAD_ENTER) &&
                (!m_multiline || aEvt.ControlDown()))
            {
                commitTextIfChanged();
                returnFocusToCanvas();
                return;
            }
            if (kc == WXK_ESCAPE)
            {
                m_textCtrl->ChangeValue(wxString::FromUTF8(m_state.value("text", std::string())));
                returnFocusToCanvas();
                return;
            }
            aEvt.Skip();
        });
        txtSz->Add(m_textCtrl, 0, wxEXPAND);

        // ---- Card 2: 字体、字号与颜色 ----
        wxBoxSizer* fontSz = nullptr;
        auto* fontCard = addCard("字体、字号与颜色", true, fontSz, &m_colorTagLbl);

        auto* barRow = new wxBoxSizer(wxHORIZONTAL);
        m_fontPicker = new FontPickerButton(fontCard, m_dark, [this](const std::string& aFont) {
            commitPatch({{"font", aFont}});
        }, 26);
        m_sizeCombo = new PresetFontSizeCombo(fontCard, m_dark, PresetFontSizeCombo::Mode::SchematicPt,
                                              [this](double aMm) {
                                                  commitPatch({{"font_size_mm", aMm}});
                                              }, 26);
        m_sizeCombo->SetMinSize(FromDIP(wxSize(76, 26)));
        m_colorBtn = new InlineColorSwatchButton(
            fontCard, m_dark,
            [this](const std::string& aHex) { commitPatch({{"color_hex", aHex}}); },
            [this]() { commitPatch({{"reset_default_color", true}}); },
            26);

        barRow->Add(m_fontPicker, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        barRow->Add(m_sizeCombo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        barRow->Add(m_colorBtn, 0, wxALIGN_CENTER_VERTICAL);
        fontSz->Add(barRow, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        auto* styRow = new wxBoxSizer(wxHORIZONTAL);
        auto makeChip = [&](const char* aLbl, const char* aTip, int aMinW, std::function<void()> aFn) {
            auto* b = new MacToolbarButton(fontCard, wxID_ANY, wxString::FromUTF8(aLbl),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinSize(FromDIP(wxSize(aMinW, 24)));
            b->SetMinHeightDip(24);
            b->SetToolTip(wxString::FromUTF8(aTip));
            b->Bind(wxEVT_BUTTON, [fn = std::move(aFn)](wxCommandEvent&) { fn(); });
            m_innerBtns.push_back(b);
            return b;
        };
        m_boldBtn   = makeChip("B", "粗体 (Bold)", 28, [this]() {
            commitPatch({{"bold", !m_state.value("bold", false)}});
        });
        m_italicBtn = makeChip("I", "斜体 (Italic)", 28, [this]() {
            commitPatch({{"italic", !m_state.value("italic", false)}});
        });
        m_sizeDownBtn = makeChip("A-", "减小一档常用字号", 32, [this]() {
            if (m_sizeCombo) m_sizeCombo->StepSize(-1);
        });
        m_sizeUpBtn = makeChip("A+", "增大一档常用字号", 32, [this]() {
            if (m_sizeCombo) m_sizeCombo->StepSize(+1);
        });
        styRow->Add(m_boldBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        styRow->Add(m_italicBtn, 0, wxALIGN_CENTER_VERTICAL);
        styRow->AddStretchSpacer(1);
        styRow->Add(m_sizeDownBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        styRow->Add(m_sizeUpBtn, 0, wxALIGN_CENTER_VERTICAL);
        fontSz->Add(styRow, 0, wxEXPAND);

        // ---- Card 3: 对齐与方向 ----
        wxBoxSizer* alSz = nullptr;
        auto* alCard = addCard("对齐与方向", true, alSz, &m_alignTagLbl);

        auto* alRow = new wxBoxSizer(wxHORIZONTAL);
        m_justGrid = new TextJustifyMatrix3x3(alCard, m_dark, [this](int aH, int aV) {
            commitPatch({{"h_justify", aH}, {"v_justify", aV}});
        });
        alRow->Add(m_justGrid, 0, wxALIGN_TOP | wxRIGHT, FromDIP(8));

        auto* rightCol = new wxBoxSizer(wxVERTICAL);
        auto* rotGrid  = new wxGridSizer(2, 2, FromDIP(4), FromDIP(4));
        static const char* kRotLbls[4] = {"0°", "90°", "180°", "270°"};
        for (int i = 0; i < 4; ++i)
        {
            const int deg = i * 90;
            auto* rb = new MacToolbarButton(alCard, wxID_ANY, wxString::FromUTF8(kRotLbls[i]),
                                            MacIconId::None, MacButtonVariant::Capsule);
            rb->SetMinHeightDip(24);
            rb->Bind(wxEVT_BUTTON, [this, deg](wxCommandEvent&) {
                commitPatch({{"rotation_deg", deg}});
            });
            m_rotBtns[i] = rb;
            m_innerBtns.push_back(rb);
            rotGrid->Add(rb, 1, wxEXPAND);
        }
        rightCol->Add(rotGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* xyRow = new wxBoxSizer(wxHORIZONTAL);
        m_xInput = MakeRoundedInput(alCard, m_dark, "X", [this]() { commitPos(); }, 40, false, true);
        m_yInput = MakeRoundedInput(alCard, m_dark, "Y", [this]() { commitPos(); }, 40, false, true);
        m_inputs.push_back(m_xInput);
        m_inputs.push_back(m_yInput);
        xyRow->Add(m_xInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        xyRow->Add(m_yInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        rightCol->Add(xyRow, 0, wxEXPAND);

        alRow->Add(rightCol, 1, wxEXPAND);
        alSz->Add(alRow, 0, wxEXPAND);

        // ---- Card 4: 高级选项（线宽 / 超链接）— DEFAULT COLLAPSED ----
        wxBoxSizer* advSz = nullptr;
        auto* advCard = addCard("高级选项（线宽 / 超链接）", false, advSz);

        auto* thRow = new wxBoxSizer(wxHORIZONTAL);
        m_autoThickCb = new wxCheckBox(advCard, wxID_ANY, wxString::FromUTF8("自动线宽"));
        m_autoThickCb->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            const bool au = m_autoThickCb->GetValue();
            if (m_thickInput.ctrl) m_thickInput.ctrl->Enable(!au);
            commitPatch({{"auto_thickness", au}});
        });
        m_thickInput = MakeRoundedInput(advCard, m_dark, "线宽", [this]() {
            double v = 0.0;
            if (m_thickInput.ctrl && ParseDoubleFlexible(SafeUtf8(m_thickInput.ctrl->GetValue()), v) && v >= 0.0)
            {
                const double mm = m_imperial ? (v * kMmPerMil) : v;
                commitPatch({{"thickness_mm", mm}});
            }
        }, 44, false, true);
        m_inputs.push_back(m_thickInput);
        thRow->Add(m_autoThickCb, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        thRow->Add(m_thickInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        advSz->Add(thRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        m_linkRow = new wxBoxSizer(wxHORIZONTAL);
        auto* lkLbl = new wxStaticText(advCard, wxID_ANY, wxString::FromUTF8("超链接"));
        lkLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
        m_formLabels.push_back(lkLbl);
        m_linkInput = MakeRoundedInput(advCard, m_dark, "https://... 或页链接", [this]() {
            if (m_linkInput.ctrl)
                commitPatch({{"hyperlink", SafeUtf8(m_linkInput.ctrl->GetValue())}});
        }, 64, false, false);
        m_inputs.push_back(m_linkInput);
        m_linkRow->Add(lkLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_linkRow->Add(m_linkInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        advSz->Add(m_linkRow, 0, wxEXPAND);

        m_scroll->SetSizer(sSz);
        BindScrollWidthClamp(m_scroll);
        root->Add(m_scroll, 1, wxEXPAND);
        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.is_object() || !aState.value("is_single_sch_text", false) ||
            !aState.contains("sch_text") || !aState["sch_text"].is_object())
        {
            return;
        }
        m_syncing  = true;
        m_imperial = (aState.value("unit_system", std::string("mm")) == "mil");
        m_state    = aState["sch_text"];
        m_multiline = m_state.value("multiline", true);

        if (m_seqHeader)
        {
            m_seqHeader->SetTitleAndBadge(m_state.value("kind_label", std::string("文本属性")),
                                          m_state.value("type_badge", std::string("SCH_TEXT")));
        }

        bool layoutChanged = false;
        if (m_textCtrl && wxWindow::FindFocus() != m_textCtrl)
        {
            const wxString wt = wxString::FromUTF8(m_state.value("text", std::string()));
            if (m_textCtrl->GetValue() != wt)
                m_textCtrl->ChangeValue(wt);
            const int targetH = FromDIP(m_multiline ? 52 : 28);
            if (m_textCtrl->GetMinSize().y != targetH)
            {
                m_textCtrl->SetMinSize(wxSize(-1, targetH));
                layoutChanged = true;
            }
        }

        if (m_fontPicker)
            m_fontPicker->SetFontName(m_state.value("font", std::string()));
        if (m_sizeCombo)
            m_sizeCombo->SetSizeMm(m_state.value("font_size_mm", 1.27), m_imperial);

        const std::string customHex = m_state.value("color_hex", std::string());
        const std::string defHex    = m_state.value("effective_default_color_hex", std::string("#0F3D7A"));
        if (m_colorBtn)
            m_colorBtn->SetColorState(customHex, defHex);
        SetStaticTextIfChanged(m_colorTagLbl, wxString::FromUTF8(customHex.empty() ? "主题默认色" : customHex));

        if (m_boldBtn)   m_boldBtn->SetActive(m_state.value("bold", false));
        if (m_italicBtn) m_italicBtn->SetActive(m_state.value("italic", false));

        const int  hj = m_state.value("h_justify", -1);
        const int  vj = m_state.value("v_justify", 1);
        const int  rot = ((m_state.value("rotation_deg", 0) % 360) + 360) % 360;
        const bool supJust = m_state.value("supports_justify", true);

        if (m_justGrid)
        {
            m_justGrid->SetJustify(hj, vj);
            if (SetWindowShownIfChanged(m_justGrid, supJust)) layoutChanged = true;
        }
        if (m_alignTagLbl)
        {
            const std::string lbl = supJust
                                        ? (FormatAlignLabelZh(hj, vj) + " · " + std::to_string(rot) + "°")
                                        : (std::to_string(rot) + "° 方向");
            SetStaticTextIfChanged(m_alignTagLbl, wxString::FromUTF8(lbl));
        }

        const int rotIdx = (rot >= 45 && rot < 135) ? 1 : ((rot >= 135 && rot < 225) ? 2 : ((rot >= 225 && rot < 315) ? 3 : 0));
        for (int i = 0; i < 4; ++i)
        {
            if (m_rotBtns[i]) m_rotBtns[i]->SetActive(i == rotIdx);
        }

        auto setSafe = [](wxTextCtrl* ctrl, const std::string& val) {
            if (!ctrl || wxWindow::FindFocus() == ctrl) return;
            const wxString wv = wxString::FromUTF8(val);
            if (ctrl->GetValue() != wv) ctrl->ChangeValue(wv);
        };
        setSafe(m_xInput.ctrl, FormatCoordForUnit(m_state.value("x_mm", 0.0), m_imperial));
        setSafe(m_yInput.ctrl, FormatCoordForUnit(m_state.value("y_mm", 0.0), m_imperial));

        const bool autoTh = m_state.value("auto_thickness", true);
        SetCheckBoxIfChanged(m_autoThickCb, autoTh);
        if (m_thickInput.ctrl)
        {
            if (m_thickInput.ctrl->IsEnabled() != !autoTh) m_thickInput.ctrl->Enable(!autoTh);
            setSafe(m_thickInput.ctrl, FormatCoordForUnit(m_state.value("thickness_mm", 0.0), m_imperial));
        }

        const bool hasLink = m_state.value("has_hyperlink", true);
        if (m_linkRow && (!m_linkInput.shell || m_linkInput.shell->IsShown() != hasLink))
        {
            m_linkRow->Show(hasLink);
            layoutChanged = true;
        }
        if (hasLink && m_linkInput.ctrl)
            setSafe(m_linkInput.ctrl, m_state.value("hyperlink", std::string()));

        m_syncing = false;
        if (layoutChanged)
        {
            RefreshSequoiaVerticalScroll(m_scroll);
        }
    }

    void SetSubTabToGeneralIfNative() override
    {
        if (m_tabSeg && m_tabSeg->GetSelectedIndex() != 0)
        {
            m_tabSeg->SetSelectedIndex(0);
            if (m_scroll) m_scroll->Show(true);
            Layout();
        }
    }

    bool FocusTextInput() override
    {
        if (!m_textCtrl) return false;
        if (m_scroll) m_scroll->Scroll(0, 0);
        m_textCtrl->SetFocus();
        m_textCtrl->SelectAll();
        return true;
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        SetBackgroundColour(c.chromeBg);
        if (m_headerPanel) m_headerPanel->SetBackgroundColour(c.chromeBg);
        if (m_seqHeader) m_seqHeader->ApplyTheme(aDark);
        if (m_tabSeg) m_tabSeg->ApplyTheme(aDark);
        if (m_scroll) m_scroll->SetBackgroundColour(c.chromeBg);
        for (auto* h : m_secHeaders) if (h) h->ApplyTheme(aDark);
        for (auto* card : m_cards) if (card) card->SetCardColours(c.cardBg, c.cardBorder);
        for (auto* t : m_metaTags)
        {
            if (t) { t->SetBackgroundColour(c.cardBg); t->SetForegroundColour(c.textSecondary); }
        }
        for (auto* l : m_formLabels)
        {
            if (l) { l->SetBackgroundColour(c.cardBg); l->SetForegroundColour(c.textSecondary); }
        }
        if (m_textCtrl)
        {
            m_textCtrl->SetBackgroundColour(c.inputBg);
            m_textCtrl->SetForegroundColour(c.textPrimary);
        }
        if (m_fontPicker) m_fontPicker->ApplyTheme(aDark);
        if (m_sizeCombo)  m_sizeCombo->ApplyTheme(aDark);
        if (m_colorBtn)   m_colorBtn->ApplyTheme(aDark);
        if (m_justGrid)   m_justGrid->ApplyTheme(aDark);
        for (auto* b : m_innerBtns) if (b) { b->SetUseParentBg(true); b->ApplyTheme(aDark); }
        for (auto& inp : m_inputs) ApplyRoundedInputTheme(inp, aDark);
        if (m_autoThickCb)
        {
            m_autoThickCb->SetBackgroundColour(c.cardBg);
            m_autoThickCb->SetForegroundColour(c.textPrimary);
        }
        Layout();
        Refresh(false);
    }

private:
    void commitPatch(nlohmann::json aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["target"] = "sch_text";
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

    void commitTextIfChanged()
    {
        if (m_syncing || !m_textCtrl) return;
        const std::string cur = SafeUtf8(m_textCtrl->GetValue());
        if (cur != m_state.value("text", std::string()))
        {
            commitPatch({{"text", cur}});
        }
    }

    void commitPos()
    {
        if (m_syncing || !m_xInput.ctrl || !m_yInput.ctrl) return;
        double xv = 0.0, yv = 0.0;
        if (ParseDoubleFlexible(SafeUtf8(m_xInput.ctrl->GetValue()), xv) &&
            ParseDoubleFlexible(SafeUtf8(m_yInput.ctrl->GetValue()), yv))
        {
            commitPatch({
                {"x_mm", m_imperial ? (xv * kMmPerMil) : xv},
                {"y_mm", m_imperial ? (yv * kMmPerMil) : yv},
            });
        }
    }

    void returnFocusToCanvas()
    {
        if (m_ownerPlayer)
        {
            if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas())
                canvas->SetFocus();
        }
    }

    LIXTEEN_WORKBENCH_HOST*   m_host         = nullptr;
    KIWAY_PLAYER*             m_ownerPlayer  = nullptr;
    bool                      m_dark         = false;
    bool                      m_imperial     = true;
    bool                      m_multiline    = true;
    bool                      m_syncing      = false;
    std::function<void(bool)> m_onWantNative;
    nlohmann::json            m_state;

    wxPanel*                  m_headerPanel  = nullptr;
    SequoiaInspectorHeader*   m_seqHeader    = nullptr;
    MacSegmentedControl*      m_tabSeg       = nullptr;
    wxScrolledWindow*         m_scroll       = nullptr;

    wxTextCtrl*               m_textCtrl     = nullptr;
    FontPickerButton*         m_fontPicker   = nullptr;
    PresetFontSizeCombo*      m_sizeCombo    = nullptr;
    InlineColorSwatchButton*  m_colorBtn     = nullptr;
    wxStaticText*             m_colorTagLbl  = nullptr;
    MacToolbarButton*         m_boldBtn      = nullptr;
    MacToolbarButton*         m_italicBtn    = nullptr;
    MacToolbarButton*         m_sizeDownBtn  = nullptr;
    MacToolbarButton*         m_sizeUpBtn    = nullptr;

    TextJustifyMatrix3x3*     m_justGrid     = nullptr;
    wxStaticText*             m_alignTagLbl  = nullptr;
    MacToolbarButton*         m_rotBtns[4]   = {nullptr, nullptr, nullptr, nullptr};
    RoundedInputBox           m_xInput;
    RoundedInputBox           m_yInput;

    wxCheckBox*               m_autoThickCb  = nullptr;
    RoundedInputBox           m_thickInput;
    wxBoxSizer*               m_linkRow      = nullptr;
    RoundedInputBox           m_linkInput;

    std::vector<InspectorSectionHeader*> m_secHeaders;
    std::vector<MacCardPanel*>           m_cards;
    std::vector<wxStaticText*>           m_metaTags;
    std::vector<wxStaticText*>           m_formLabels;
    std::vector<MacToolbarButton*>       m_innerBtns;
    std::vector<RoundedInputBox>         m_inputs;
};

}  // namespace

LIXTEEN_SCH_TEXT_INSPECTOR_PANEL* CreateSchTextInspectorPanel(
    wxWindow*                 aParent,
    LIXTEEN_WORKBENCH_HOST*   aHost,
    KIWAY_PLAYER*             aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode)
{
    return new SchTextInspectorPanelImpl(aParent, aHost, aOwnerPlayer, std::move(aOnWantNativeMode));
}

}  // namespace lixteen::wb
