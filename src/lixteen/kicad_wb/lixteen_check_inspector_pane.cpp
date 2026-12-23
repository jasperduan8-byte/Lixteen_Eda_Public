#include "kicad_wb/lixteen_check_inspector_pane.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/workbench/hotkey_keymap.h"

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <memory>

namespace lixteen::wb
{

namespace
{

inline std::string Utf8FromWx(const wxString& aStr) { return lixteen::wb::SafeUtf8(aStr); }

wxString FitTextEndEllipsis(wxGraphicsContext& aGc, const wxString& aText, double aMaxWidth)
{
    if (aMaxWidth <= 4.0 || aText.IsEmpty())
    {
        return wxEmptyString;
    }
    double tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
    aGc.GetTextExtent(aText, &tw, &th, &td, &te);
    if (tw <= aMaxWidth)
    {
        return aText;
    }

    const wxString ell = wxString::FromUTF8("…");
    size_t         lo  = 0;
    size_t         hi  = aText.length();
    while (lo < hi)
    {
        const size_t   mid = (lo + hi + 1) / 2;
        const wxString sub = aText.Left(mid) + ell;
        aGc.GetTextExtent(sub, &tw, &th, &td, &te);
        if (tw <= aMaxWidth)
        {
            lo = mid;
        }
        else
        {
            hi = mid - 1;
        }
    }
    return (lo > 0) ? (aText.Left(lo) + ell) : ell;
}

void DrawCompactBadge(wxGraphicsContext& aGc,
                      const wxFont&      aFont,
                      const wxString&    aText,
                      double             aX,
                      double             aY,
                      double             aHeight,
                      const wxColour&    aFill,
                      const wxColour&    aBorder,
                      const wxColour&    aTextFg,
                      double             aPadX,
                      double*            aOutWidth)
{
    aGc.SetFont(aFont, aTextFg);
    double tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
    aGc.GetTextExtent(aText, &tw, &th, &td, &te);
    const double w = tw + aPadX * 2.0;

    aGc.SetBrush(wxBrush(aFill));
    aGc.SetPen(aBorder.IsOk() ? wxPen(aBorder, 1.0) : *wxTRANSPARENT_PEN);
    aGc.DrawRoundedRectangle(aX, aY, w, aHeight, aHeight * 0.45);
    aGc.DrawText(aText, aX + aPadX, aY + (aHeight - th) * 0.5);
    if (aOutWidth)
    {
        *aOutWidth = w;
    }
}

std::vector<wxString> WrapWxLines(wxGraphicsContext& aGc,
                                  const wxString&    aText,
                                  double             aMaxWidth,
                                  size_t             aMaxLines)
{
    std::vector<wxString> lines;
    if (aText.IsEmpty() || aMaxWidth <= 12.0 || aMaxLines == 0)
    {
        return lines;
    }

    wxString normalized = aText;
    normalized.Replace(wxS("\r\n"), wxS(" "));
    normalized.Replace(wxS("\n"), wxS(" · "));

    size_t pos = 0;
    while (pos < normalized.length() && lines.size() < aMaxLines)
    {
        size_t lo = pos + 1;
        size_t hi = normalized.length();
        while (lo < hi)
        {
            const size_t   mid = (lo + hi + 1) / 2;
            const wxString seg = normalized.Mid(pos, mid - pos);
            double         tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
            aGc.GetTextExtent(seg, &tw, &th, &td, &te);
            if (tw <= aMaxWidth)
            {
                lo = mid;
            }
            else
            {
                hi = mid - 1;
            }
        }

        // Prefer breaking at ASCII space / separator when available
        size_t takeEnd = lo;
        if (takeEnd < normalized.length())
        {
            for (size_t back = takeEnd; back > pos + 4; --back)
            {
                const wxUniChar ch = normalized[back - 1];
                if (ch == ' ' || ch == ',' || ch == ';' || ch == '|')
                {
                    takeEnd = back;
                    break;
                }
            }
        }

        wxString lineTxt = normalized.Mid(pos, takeEnd - pos).Trim(false);
        pos              = takeEnd;
        while (pos < normalized.length() && normalized[pos] == ' ')
        {
            ++pos;
        }

        if (lines.size() + 1 == aMaxLines && pos < normalized.length())
        {
            lineTxt = FitTextEndEllipsis(aGc, lineTxt + normalized.Mid(pos), aMaxWidth);
        }
        lines.push_back(std::move(lineTxt));
    }

    return lines;
}

void SeverityPaletteTokens(lixteen::workbench::DiagnosticSeverity aSev,
                           const MacThemePalette&                aPal,
                           wxColour&                             aAccent,
                           wxColour&                             aFill,
                           wxColour&                             aFg)
{
    using Sev = lixteen::workbench::DiagnosticSeverity;
    switch (aSev)
    {
        case Sev::Error:
            aAccent = aPal.accentRed;
            aFill   = aPal.accentRedSoftBg;
            aFg     = aPal.accentRedSoftFg;
            return;
        case Sev::Warning:
            aAccent = aPal.accentAmber;
            aFill   = aPal.accentAmberSoftBg;
            aFg     = aPal.accentAmberSoftFg;
            return;
        case Sev::Unconnected:
            aAccent = aPal.accentCopper;
            aFill   = aPal.accentCopperSoftBg;
            aFg     = aPal.accentCopperSoftFg;
            return;
        case Sev::Info:
        default:
            aAccent = aPal.accentViolet;
            aFill   = aPal.accentVioletSoftBg;
            aFg     = aPal.accentVioletSoftFg;
            return;
    }
}

void SourceBadgeTokens(lixteen::workbench::DiagnosticSource aSrc,
                       const MacThemePalette&              aPal,
                       wxString&                           aShortLabel,
                       wxColour&                           aFill,
                       wxColour&                           aFg)
{
    using Src = lixteen::workbench::DiagnosticSource;
    switch (aSrc)
    {
        case Src::Erc:
            aShortLabel = wxS("ERC");
            aFill       = aPal.accentTealSoftBg;
            aFg         = aPal.accentTealSoftFg;
            return;
        case Src::Drc:
            aShortLabel = wxS("DRC");
            aFill       = aPal.accentCopperSoftBg;
            aFg         = aPal.accentCopperSoftFg;
            return;
        case Src::AiCheck:
            aShortLabel = wxS("AI");
            aFill       = aPal.accentVioletSoftBg;
            aFg         = aPal.accentVioletSoftFg;
            return;
        case Src::Import:
            aShortLabel = wxString::FromUTF8("导入");
            aFill       = aPal.accentBlueSoftBg;
            aFg         = aPal.accentBlueSoftFg;
            return;
        case Src::System:
        default:
            aShortLabel = wxString::FromUTF8("系统");
            aFill       = aPal.btnCapsuleBg;
            aFg         = aPal.textSecondary;
            return;
    }
}

}  // namespace

class LIXTEEN_CHECK_INSPECTOR_PANE::AlertBannerCtrl : public wxPanel
{
public:
    explicit AlertBannerCtrl(wxWindow* aParent) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                    wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(120, 32)));
        Bind(wxEVT_PAINT, &AlertBannerCtrl::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetSummary(const lixteen::workbench::DiagnosticCounts& aCounts,
                    bool                                        aHasRunOnce,
                    bool                                        aAiRunning,
                    LIXTEEN_THEME_MODE                          aMode,
                    EditorCheckContext                          aContext,
                    const wxString&                             aAiBannerText    = wxEmptyString,
                    const wxString&                             aDrcCoverageNote = wxEmptyString,
                    bool                                        aDrcMissingParity = false)
    {
        m_counts           = aCounts;
        m_hasRunOnce       = aHasRunOnce;
        m_aiRunning        = aAiRunning;
        m_mode             = aMode;
        m_editorContext    = aContext;
        m_drcCoverageNote  = aDrcCoverageNote;
        m_drcMissingParity = aDrcMissingParity;
        if (!aAiBannerText.IsEmpty())
        {
            m_aiBannerText = aAiBannerText;
        }
        Refresh();
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_mode);
        dc.SetBackground(wxBrush(pal.chromeBg));
        dc.Clear();

        const wxSize sz = GetClientSize();
        if (sz.x <= 4 || sz.y <= 4)
        {
            return;
        }

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        wxColour bgCol     = pal.subBarBg;
        wxColour borderCol = pal.hairline;
        wxColour dotCol    = pal.textSecondary;
        wxColour fgCol     = pal.textPrimary;
        wxString text = wxString::FromUTF8(
            m_editorContext == EditorCheckContext::SchematicErc
                ? "原理图 ERC 尚未运行 · 点击下方开始"
                : (m_editorContext == EditorCheckContext::PcbDrc
                       ? "PCB DRC 尚未运行 · 点击下方开始"
                       : "尚未运行检查 · 点击下方开始"));

        const size_t warnTotal = m_counts.warnings + m_counts.unconnected;
        if (m_aiRunning)
        {
            bgCol     = pal.accentVioletSoftBg;
            borderCol = pal.accentViolet;
            dotCol    = pal.accentViolet;
            fgCol     = pal.accentVioletSoftFg;
            text      = m_aiBannerText.IsEmpty()
                            ? wxString::FromUTF8("AI 正在深度审查原理图与 PCB...")
                            : m_aiBannerText;
        }
        else if (m_counts.errors > 0)
        {
            bgCol     = pal.accentRedSoftBg;
            borderCol = pal.accentRed;
            dotCol    = pal.accentRed;
            fgCol     = pal.accentRedSoftFg;
            text      = wxString::FromUTF8("发现 " + std::to_string(m_counts.errors) + " 项错误" +
                                           (warnTotal > 0 ? (" · " + std::to_string(warnTotal) + " 警告") : ""));
        }
        else if (warnTotal > 0)
        {
            bgCol     = pal.accentAmberSoftBg;
            borderCol = pal.accentAmber;
            dotCol    = pal.accentAmber;
            fgCol     = pal.accentAmberSoftFg;
            text      = wxString::FromUTF8("0 错误 · " + std::to_string(warnTotal) + " 项警告/未连接");
        }
        else if (m_counts.info > 0)
        {
            bgCol     = pal.accentVioletSoftBg;
            borderCol = pal.accentViolet;
            dotCol    = pal.accentViolet;
            fgCol     = pal.accentVioletSoftFg;
            text      = wxString::FromUTF8("已检查 · " + std::to_string(m_counts.info) + " 条审查提示");
        }
        else if (m_hasRunOnce)
        {
            if (!m_drcCoverageNote.IsEmpty() && m_drcMissingParity)
            {
                bgCol     = pal.accentAmberSoftBg;
                borderCol = pal.accentAmber;
                dotCol    = pal.accentAmber;
                fgCol     = pal.accentAmberSoftFg;
                text      = wxString::FromUTF8("0 错误 0 警告 · ") + m_drcCoverageNote;
            }
            else if (!m_drcCoverageNote.IsEmpty())
            {
                bgCol     = pal.accentGreenSoftBg;
                borderCol = pal.accentGreen;
                dotCol    = pal.accentGreen;
                fgCol     = pal.accentGreenSoftFg;
                text      = wxString::FromUTF8("0 错误 0 警告 · ") + m_drcCoverageNote;
            }
            else
            {
                bgCol     = pal.accentGreenSoftBg;
                borderCol = pal.accentGreen;
                dotCol    = pal.accentGreen;
                fgCol     = pal.accentGreenSoftFg;
                text      = wxString::FromUTF8(
                    m_editorContext == EditorCheckContext::SchematicErc
                        ? "原理图 ERC 通过 · 0 错误 0 警告"
                        : (m_editorContext == EditorCheckContext::PcbDrc
                               ? "PCB DRC 通过 · 0 错误 0 警告"
                               : "全部规范通过 · 0 错误 0 警告"));
            }
        }

        const double r = static_cast<double>(FromDIP(8));
        gc->SetBrush(wxBrush(bgCol));
        const wxColour softEdge(
            static_cast<unsigned char>((bgCol.Red() * 3 + borderCol.Red()) / 4),
            static_cast<unsigned char>((bgCol.Green() * 3 + borderCol.Green()) / 4),
            static_cast<unsigned char>((bgCol.Blue() * 3 + borderCol.Blue()) / 4));
        gc->SetPen(wxPen(softEdge, 1.0));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, r);

        const double dotR = static_cast<double>(FromDIP(3.5));
        const double dotX = static_cast<double>(FromDIP(10));
        const double dotY = sz.y * 0.5 - dotR;
        gc->SetBrush(wxBrush(dotCol));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawEllipse(dotX, dotY, dotR * 2.0, dotR * 2.0);
        gc.reset();

        const wxFont f    = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD);
        const int    txtX = static_cast<int>(std::lround(dotX + dotR * 2.0)) + FromDIP(8);
        const int    maxW = std::max(16, sz.x - txtX - FromDIP(10));
        dc.SetFont(f);
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetTextForeground(fgCol);
        const wxString draw = wxControl::Ellipsize(text, dc, wxELLIPSIZE_END, maxW);
        int tw = 0, th = 0;
        dc.GetTextExtent(draw, &tw, &th);
        dc.DrawText(draw, txtX, (sz.y - th) / 2);
    }

    lixteen::workbench::DiagnosticCounts m_counts;
    bool                                 m_hasRunOnce      = false;
    bool                                 m_aiRunning       = false;
    bool                                 m_drcMissingParity = false;
    wxString                             m_aiBannerText;
    wxString                             m_drcCoverageNote;
    LIXTEEN_THEME_MODE                   m_mode          = LIXTEEN_THEME_MODE::DARK;
    EditorCheckContext                   m_editorContext = EditorCheckContext::All;
};

class LIXTEEN_CHECK_INSPECTOR_PANE::FilterIconCtrl : public wxPanel
{
public:
    FilterIconCtrl(wxWindow* aParent, LIXTEEN_THEME_MODE aMode) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                    wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE),
            m_mode(aMode)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(16, 16)));
        SetMaxSize(FromDIP(wxSize(16, 16)));
        Bind(wxEVT_PAINT, &FilterIconCtrl::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void ApplyMode(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        Refresh();
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_mode);
        dc.SetBackground(wxBrush(pal.surfaceBg));
        dc.Clear();
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        const wxSize sz = GetClientSize();
        const double ic = static_cast<double>(FromDIP(12));
        DrawMacVectorIcon(*gc, MacIconId::SearchSpotlight,
                          (sz.x - ic) * 0.5, (sz.y - ic) * 0.5, ic,
                          pal.textSecondary, 1.5);
    }

    LIXTEEN_THEME_MODE m_mode = LIXTEEN_THEME_MODE::DARK;
};

class LIXTEEN_CHECK_INSPECTOR_PANE::DetailCardCtrl : public wxPanel
{
public:
    explicit DetailCardCtrl(wxWindow* aParent) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                    wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(120, LixteenScaleUiDip(70))));
        Bind(wxEVT_PAINT, &DetailCardCtrl::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetEntry(std::optional<lixteen::workbench::DiagnosticEntry> aEntry,
                  LIXTEEN_THEME_MODE                                 aMode,
                  const wxString&                                    aIdleOverrideHint = wxEmptyString)
    {
        m_entry        = std::move(aEntry);
        m_mode         = aMode;
        m_idleHintText = aIdleOverrideHint;
        Refresh();
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_mode);
        dc.SetBackground(wxBrush(pal.chromeBg));
        dc.Clear();

        const wxSize sz = GetClientSize();
        if (sz.x <= 6 || sz.y <= 6)
        {
            return;
        }

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        gc->SetBrush(wxBrush(pal.surfaceBg));
        gc->SetPen(wxPen(pal.hairline, 1.0));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

        const int padX = FromDIP(10);
        const int padY = FromDIP(8);
        const int maxW = std::max(28, sz.x - padX * 2);

        wxColour accentCol, fillCol, fgCol;
        if (m_entry.has_value())
        {
            SeverityPaletteTokens(m_entry->severity, pal, accentCol, fillCol, fgCol);
            gc->SetBrush(wxBrush(accentCol));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(FromDIP(2), FromDIP(8), FromDIP(3), sz.y - FromDIP(16), 1.5);
        }

        // Wrap text cleanly with airy 1.42x line height using crisp native GDI rounded font
        auto wrapDcLines = [](wxDC& aDc, const wxString& aText, int aMaxW, size_t aMaxLines) -> std::vector<wxString>
        {
            std::vector<wxString> out;
            if (aText.IsEmpty() || aMaxW <= 16 || aMaxLines == 0) return out;
            wxString norm = aText;
            norm.Replace(wxS("\r\n"), wxS(" "));
            norm.Replace(wxS("\n"), wxS(" · "));
            size_t pos = 0;
            while (pos < norm.length() && out.size() < aMaxLines)
            {
                size_t lo = pos + 1, hi = norm.length();
                while (lo < hi)
                {
                    const size_t mid = (lo + hi + 1) / 2;
                    int tw = 0, th = 0;
                    aDc.GetTextExtent(norm.Mid(pos, mid - pos), &tw, &th);
                    if (tw <= aMaxW) lo = mid; else hi = mid - 1;
                }
                size_t takeEnd = lo;
                if (takeEnd < norm.length())
                {
                    for (size_t back = takeEnd; back > pos + 4; --back)
                    {
                        const wxUniChar ch = norm[back - 1];
                        if (ch == ' ' || ch == ',' || ch == ';' || ch == '|') { takeEnd = back; break; }
                    }
                }
                wxString ln = norm.Mid(pos, takeEnd - pos).Trim(false);
                pos = takeEnd;
                while (pos < norm.length() && norm[pos] == ' ') ++pos;
                if (out.size() + 1 == aMaxLines && pos < norm.length())
                {
                    ln = wxControl::Ellipsize(ln + norm.Mid(pos), aDc, wxELLIPSIZE_END, aMaxW);
                }
                out.push_back(std::move(ln));
            }
            return out;
        };

        gc.reset();
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);

        if (!m_entry.has_value())
        {
            const wxFont hintFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);
            dc.SetFont(hintFont);
            dc.SetTextForeground(pal.textSecondary);
            int dummyW = 0, th = 0;
            dc.GetTextExtent(wxS("Ag"), &dummyW, &th);
            const int lineH = std::max(th + FromDIP(5), static_cast<int>(std::lround(th * 1.42)));
            const wxString hint = m_idleHintText.IsEmpty()
                                      ? wxString::FromUTF8("单击查看完整诊断详情 · 双击违规项直接跳转并缩放定位到画布")
                                      : m_idleHintText;
            const auto lines = wrapDcLines(dc, hint, maxW, 3);
            int y = padY + FromDIP(2);
            for (const wxString& ln : lines)
            {
                dc.DrawText(ln, padX, y);
                y += lineH;
            }
            return;
        }

        const std::string body = !m_entry->detail.empty() ? m_entry->detail : m_entry->title;
        std::string full = body;
        if (!m_entry->location.empty())
        {
            full += "  [位置: " + m_entry->location + "]";
        }

        const wxFont bodyFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        dc.SetFont(bodyFont);
        dc.SetTextForeground(pal.textPrimary);
        int dummyW = 0, th = 0;
        dc.GetTextExtent(wxS("Ag"), &dummyW, &th);
        const int lineH = std::max(th + FromDIP(5), static_cast<int>(std::lround(th * 1.42)));
        const auto lines = wrapDcLines(dc, wxString::FromUTF8(full), maxW - FromDIP(4), 3);
        int y = padY;
        for (const wxString& ln : lines)
        {
            dc.DrawText(ln, padX + FromDIP(4), y);
            y += lineH;
        }
    }

    std::optional<lixteen::workbench::DiagnosticEntry> m_entry;
    wxString                                           m_idleHintText;
    LIXTEEN_THEME_MODE                                 m_mode = LIXTEEN_THEME_MODE::DARK;
};

class LIXTEEN_CHECK_INSPECTOR_PANE::GroupedCheckListBox : public wxVListBox
{
public:
    GroupedCheckListBox(LIXTEEN_CHECK_INSPECTOR_PANE* aOwner, wxWindow* aParent) :
            wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_owner(aOwner)
    {
        ApplyMode(aOwner ? aOwner->m_themeMode : LIXTEEN_THEME_MODE::DARK);

        auto hitRowAt = [this](const wxPoint& aPos) -> int
        {
            const wxSize csz = GetClientSize();
            if (aPos.x < 0 || aPos.x >= csz.x || aPos.y < 0 || aPos.y >= csz.y)
            {
                return wxNOT_FOUND;
            }
            const int row = VirtualHitTest(aPos.y);
            if (row == wxNOT_FOUND || !m_owner ||
                static_cast<size_t>(row) >= m_owner->m_rows.size())
            {
                return wxNOT_FOUND;
            }
            return row;
        };

        Bind(wxEVT_LEFT_DOWN, [this, hitRowAt](wxMouseEvent& aEvt)
        {
            const int hit = hitRowAt(aEvt.GetPosition());
            if (hit != wxNOT_FOUND)
            {
                SetFocus();
                const auto& row = m_owner->m_rows[static_cast<size_t>(hit)];
                if (row.is_group)
                {
                    m_owner->toggleGroupAtRow(static_cast<size_t>(hit));
                    return;
                }
                SetSelection(hit);
                m_owner->onRowActivated(hit, false);
                return;
            }
            aEvt.Skip();
        });

        Bind(wxEVT_LEFT_DCLICK, [this, hitRowAt](wxMouseEvent& aEvt)
        {
            const int hit = hitRowAt(aEvt.GetPosition());
            if (hit != wxNOT_FOUND)
            {
                const auto& row = m_owner->m_rows[static_cast<size_t>(hit)];
                if (row.is_group)
                {
                    m_owner->toggleGroupAtRow(static_cast<size_t>(hit));
                    return;
                }
                SetSelection(hit);
                m_owner->onRowActivated(hit, true);
                return;
            }
            aEvt.Skip();
        });

        Bind(wxEVT_LISTBOX, [this](wxCommandEvent&)
        {
            if (m_owner)
            {
                m_owner->onRowActivated(GetSelection(), false);
            }
        });

        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt)
        {
            if (!m_owner)
            {
                aEvt.Skip();
                return;
            }
            const int key = aEvt.GetKeyCode();
            if (key == WXK_DOWN || key == WXK_NUMPAD_DOWN)
            {
                m_owner->StepSelection(1);
                return;
            }
            if (key == WXK_UP || key == WXK_NUMPAD_UP)
            {
                m_owner->StepSelection(-1);
                return;
            }
            if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER)
            {
                const int sel = GetSelection();
                if (sel != wxNOT_FOUND && static_cast<size_t>(sel) < m_owner->m_rows.size())
                {
                    if (m_owner->m_rows[static_cast<size_t>(sel)].is_group)
                    {
                        m_owner->toggleGroupAtRow(static_cast<size_t>(sel));
                    }
                    else
                    {
                        m_owner->onRowActivated(sel, true);
                    }
                }
                return;
            }
            aEvt.Skip();
        });
    }

    void ApplyMode(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        const MacThemePalette pal = GetMacPalette(aMode);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
        Refresh();
    }

    void SyncRows()
    {
        SetItemCount(m_owner ? m_owner->m_rows.size() : 0);
        RefreshAll();
    }

protected:
    wxCoord OnMeasureItem(size_t aN) const override
    {
        if (m_owner && aN < m_owner->m_rows.size() && m_owner->m_rows[aN].is_group)
        {
            return FromDIP(LixteenScaleUiDip(32));
        }
        return FromDIP(LixteenScaleUiDip(56));
    }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override
    {
        const MacThemePalette pal = GetMacPalette(m_mode);
        if (m_owner && aN < m_owner->m_rows.size() && m_owner->m_rows[aN].is_group)
        {
            aDc.SetBrush(wxBrush(pal.subBarBg));
            aDc.SetPen(*wxTRANSPARENT_PEN);
            aDc.DrawRectangle(aRect);
            aDc.SetPen(wxPen(pal.hairline, 1));
            aDc.DrawLine(aRect.x, aRect.GetBottom(), aRect.GetRight(), aRect.GetBottom());
            return;
        }

        const bool sel = IsSelected(aN);
        aDc.SetBrush(wxBrush(sel ? pal.accentSoftBg : pal.surfaceBg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRectangle(aRect);
        aDc.SetPen(wxPen(pal.hairline, 1));
        aDc.DrawLine(aRect.x + FromDIP(14), aRect.GetBottom(),
                     aRect.GetRight() - FromDIP(6), aRect.GetBottom());
    }

    void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override
    {
        if (!m_owner || aN >= m_owner->m_rows.size())
        {
            return;
        }
        const VisibleRow& row = m_owner->m_rows[aN];
        if (row.group_idx >= m_owner->m_groups.size())
        {
            return;
        }
        const auto&           grp = m_owner->m_groups[row.group_idx];
        const MacThemePalette pal = GetMacPalette(m_mode);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const wxFont tagFont   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);
        const wxFont grpFont   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD);
        const wxFont priFont   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_SEMIBOLD);
        const wxFont subFont   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);

        if (row.is_group)
        {
            const bool collapsed =
                m_owner->m_collapsedKeys.find(grp.group_key) != m_owner->m_collapsedKeys.end();

            wxString srcLabel;
            wxColour srcFill, srcFg;
            SourceBadgeTokens(grp.source, pal, srcLabel, srcFill, srcFg);

            wxColour sevAccent, sevFill, sevFg;
            SeverityPaletteTokens(grp.worst_severity, pal, sevAccent, sevFill, sevFg);
            std::string sevShort = "建议 ";
            if (grp.worst_severity == lixteen::workbench::DiagnosticSeverity::Error)
                sevShort = "错误 ";
            else if (grp.worst_severity == lixteen::workbench::DiagnosticSeverity::Warning)
                sevShort = "警告 ";
            else if (grp.worst_severity == lixteen::workbench::DiagnosticSeverity::Unconnected)
                sevShort = "未连 ";
            const wxString cntText = wxString::FromUTF8(sevShort + std::to_string(grp.counts.total));

            aDc.SetFont(tagFont);
            int stw = 0, sth = 0, ctw = 0, cth = 0;
            aDc.GetTextExtent(srcLabel, &stw, &sth);
            aDc.GetTextExtent(cntText, &ctw, &cth);
            const int pillH = FromDIP(LixteenScaleUiDip(18));
            const int pillY = aRect.y + (aRect.height - pillH) / 2;
            const int srcW  = stw + FromDIP(12);
            const int srcX  = aRect.x + FromDIP(22);
            const int cntW  = ctw + FromDIP(12);
            const int cntX  = aRect.GetRight() - cntW - FromDIP(8);

            // Vector chevron + badge shapes
            const double cx = aRect.x + FromDIP(12);
            const double cy = aRect.y + aRect.height * 0.5;
            const double r  = static_cast<double>(FromDIP(3));
            gc->SetPen(wxPen(pal.textSecondary, 1.5, wxPENSTYLE_SOLID));
            wxGraphicsPath chev = gc->CreatePath();
            if (collapsed)
            {
                chev.MoveToPoint(cx - r * 0.6, cy - r);
                chev.AddLineToPoint(cx + r * 0.7, cy);
                chev.AddLineToPoint(cx - r * 0.6, cy + r);
            }
            else
            {
                chev.MoveToPoint(cx - r, cy - r * 0.5);
                chev.AddLineToPoint(cx, cy + r * 0.7);
                chev.AddLineToPoint(cx + r, cy - r * 0.5);
            }
            gc->StrokePath(chev);

            gc->SetBrush(wxBrush(srcFill));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(srcX, pillY, srcW, pillH, FromDIP(5));

            gc->SetBrush(wxBrush(sevFill));
            gc->SetPen(wxPen(sevAccent, 1.0));
            gc->DrawRoundedRectangle(cntX + 0.5, pillY + 0.5, cntW - 1.0, pillH - 1.0, FromDIP(5));
            gc.reset();

            aDc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
            aDc.SetFont(tagFont);
            aDc.SetTextForeground(srcFg);
            aDc.DrawText(srcLabel, srcX + (srcW - stw) / 2, pillY + (pillH - sth) / 2);
            aDc.SetTextForeground(sevFg);
            aDc.DrawText(cntText, cntX + (cntW - ctw) / 2, pillY + (pillH - cth) / 2);

            aDc.SetFont(grpFont);
            aDc.SetTextForeground(pal.textPrimary);
            const int titleX = srcX + srcW + FromDIP(7);
            const int titleW = std::max(24, cntX - titleX - FromDIP(8));
            const wxString titleDraw = wxControl::Ellipsize(
                wxString::FromUTF8(grp.display_title), aDc, wxELLIPSIZE_END, titleW);
            int ttw = 0, tth = 0;
            aDc.GetTextExtent(titleDraw, &ttw, &tth);
            aDc.DrawText(titleDraw, titleX, aRect.y + (aRect.height - tth) / 2);
            return;
        }

        if (row.item_idx >= grp.items.size())
        {
            return;
        }
        const auto& entry = grp.items[row.item_idx];
        const bool  sel   = IsSelected(aN);

        wxColour sevAccent, sevFill, sevFg;
        SeverityPaletteTokens(entry.severity, pal, sevAccent, sevFill, sevFg);

        const wxString sevText = wxString::FromUTF8(
            std::string(lixteen::workbench::DiagnosticSeverityLabel(entry.severity)));
        aDc.SetFont(tagFont);
        int btw = 0, bth = 0;
        aDc.GetTextExtent(sevText, &btw, &bth);
        const int pillH = FromDIP(LixteenScaleUiDip(17));
        const int pillW = btw + FromDIP(10);
        const int row1Y = aRect.y + FromDIP(6);

        // 3 DIP left severity stripe + badge pill
        gc->SetBrush(wxBrush(sel ? pal.accent : sevAccent));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRoundedRectangle(aRect.x + FromDIP(5), aRect.y + FromDIP(6),
                                 FromDIP(3), aRect.height - FromDIP(12), 1.5);
        gc->SetBrush(wxBrush(sevFill));
        gc->DrawRoundedRectangle(aRect.x + FromDIP(14), row1Y, pillW, pillH, FromDIP(4));
        gc.reset();

        aDc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        aDc.SetFont(tagFont);
        aDc.SetTextForeground(sevFg);
        aDc.DrawText(sevText, aRect.x + FromDIP(14) + (pillW - btw) / 2, row1Y + (pillH - bth) / 2);

        const std::string rawPrimary = !entry.title.empty() ? entry.title : entry.detail;
        const std::string primary =
            lixteen::workbench::FormatSemanticDiagnosticTitle(rawPrimary, entry.detail);
        aDc.SetFont(priFont);
        aDc.SetTextForeground(pal.textPrimary);
        const int priX    = aRect.x + FromDIP(20) + pillW;
        const int priMaxW = std::max(24, aRect.GetRight() - priX - FromDIP(8));
        const wxString priDraw = wxControl::Ellipsize(wxString::FromUTF8(primary), aDc, wxELLIPSIZE_END, priMaxW);
        int ptw = 0, pth = 0;
        aDc.GetTextExtent(priDraw, &ptw, &pth);
        aDc.DrawText(priDraw, priX, row1Y + (pillH - pth) / 2);

        // Second line: rule code + sheet/layer coordinates (never leading with raw coordinates on line 1)
        std::string subLine;
        if (!entry.code.empty() && entry.code != primary)
        {
            subLine = entry.code;
        }
        if (!entry.location.empty())
        {
            if (!subLine.empty()) subLine += "  ·  位置: ";
            subLine += entry.location;
        }
        else if (subLine.empty())
        {
            subLine = entry.detail;
        }
        aDc.SetFont(subFont);
        aDc.SetTextForeground(pal.textSecondary);
        const int subMaxW = std::max(24, aRect.width - FromDIP(24));
        const wxString subDraw = wxControl::Ellipsize(wxString::FromUTF8(subLine), aDc, wxELLIPSIZE_END, subMaxW);
        const int row2Y = row1Y + std::max(pillH, pth) + FromDIP(5);
        aDc.DrawText(subDraw, aRect.x + FromDIP(14), row2Y);
    }

private:
    LIXTEEN_CHECK_INSPECTOR_PANE* m_owner = nullptr;
    LIXTEEN_THEME_MODE            m_mode  = LIXTEEN_THEME_MODE::DARK;
};

LIXTEEN_CHECK_INSPECTOR_PANE::LIXTEEN_CHECK_INSPECTOR_PANE(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN),
        m_host(aHost)
{
    SetMinSize(FromDIP(wxSize(188, 200)));

    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Top Alert Banner (Check Inspector lives inside Left Dock; Right Dock is dedicated to AI)
    auto* bannerRow = new wxBoxSizer(wxHORIZONTAL);
    m_alertBanner   = new AlertBannerCtrl(this);
    bannerRow->Add(m_alertBanner, 1, wxALIGN_CENTER_VERTICAL);

    m_toAgentBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("AI"),
        MacIconId::AiSparkles, MacButtonVariant::Capsule);
    m_toAgentBtn->SetUseParentBg(true);
    m_toAgentBtn->SetMinHeightDip(27);
    m_toAgentBtn->Hide();
    m_buttons.push_back(m_toAgentBtn);
    bannerRow->Add(m_toAgentBtn, 0, wxALIGN_CENTER_VERTICAL);

    m_dockPosBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("⇄ 位置"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_dockPosBtn->SetUseParentBg(true);
    m_dockPosBtn->SetMinHeightDip(27);
    m_dockPosBtn->Hide();
    m_buttons.push_back(m_dockPosBtn);
    bannerRow->Add(m_dockPosBtn, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(bannerRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    // 2. Quick Run Action Strip
    auto* actionRow = new wxBoxSizer(wxHORIZONTAL);

    m_runBothBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("ERC+DRC"),
        MacIconId::RuleCheck, MacButtonVariant::Capsule);
    m_runBothBtn->SetUseParentBg(true);
    m_runBothBtn->SetMinHeightDip(26);
    m_runBothBtn->SetToolTip(wxString::FromUTF8("运行原理图 ERC + PCB DRC 联合检查 (F7)"));
    m_runBothBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            if (m_editorContext == EditorCheckContext::SchematicErc)
                m_host->OpenInteractiveErcDialog();
            else if (m_editorContext == EditorCheckContext::PcbDrc)
                m_host->OpenInteractiveDrcDialog();
            else
                m_host->RunLiveChecks(true, true);
        }
    });
    m_buttons.push_back(m_runBothBtn);
    actionRow->Add(m_runBothBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_runErcBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("ERC"),
        MacIconId::None, MacButtonVariant::Ghost);
    m_runErcBtn->SetUseParentBg(true);
    m_runErcBtn->SetMinHeightDip(25);
    m_runErcBtn->SetToolTip(wxString::FromUTF8("仅运行原理图电气规则检查 (ERC)"));
    m_runErcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenInteractiveErcDialog();
        }
    });
    m_buttons.push_back(m_runErcBtn);
    actionRow->Add(m_runErcBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_drcConfigBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("检查项..."),
        MacIconId::None, MacButtonVariant::Capsule);
    m_drcConfigBtn->SetUseParentBg(true);
    m_drcConfigBtn->SetMinHeightDip(25);
    m_drcConfigBtn->SetToolTip(wxString::FromUTF8("配置本次要执行的 PCB DRC 检查项（运行完自动同步到左侧检查栏）"));
    m_drcConfigBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenPcbDrcConfigDialog();
        }
    });
    m_buttons.push_back(m_drcConfigBtn);
    actionRow->Add(m_drcConfigBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_runDrcBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("DRC"),
        MacIconId::None, MacButtonVariant::Ghost);
    m_runDrcBtn->SetUseParentBg(true);
    m_runDrcBtn->SetMinHeightDip(25);
    m_runDrcBtn->SetToolTip(wxString::FromUTF8("按上次已选检查项一键静默重跑 PCB DRC 并刷新列表"));
    m_runDrcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->RunLiveChecks(false, true);
        }
    });
    m_buttons.push_back(m_runDrcBtn);
    actionRow->Add(m_runDrcBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    actionRow->AddStretchSpacer(1);

    m_aiScopeBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("范围: 自动"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_aiScopeBtn->SetUseParentBg(true);
    m_aiScopeBtn->SetHasDropdown(true);
    m_aiScopeBtn->SetMinHeightDip(26);
    m_aiScopeBtn->SetFlexibleWidth(true, 76);
    m_aiScopeBtn->SetToolTip(wxString::FromUTF8("选择 AI 审查范围：按设计进度自动判断 / 仅原理图 / 仅 PCB / 原理图+PCB"));
    m_aiScopeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onAiScopeDropdown(); });
    m_buttons.push_back(m_aiScopeBtn);
    actionRow->Add(m_aiScopeBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_aiCheckBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("AI审查"),
        MacIconId::AiSparkles, MacButtonVariant::Capsule);
    m_aiCheckBtn->SetUseParentBg(true);
    m_aiCheckBtn->SetMinHeightDip(25);
    const std::string aiRevSc =
        m_host ? m_host->GetEffectiveShortcut("lixteen.ai_design_review") : std::string("Ctrl+Alt+A");
    m_aiCheckBtn->SetToolTip(wxString::FromUTF8(
        "执行大模型硬件设计规范审查 (" + (aiRevSc.empty() ? std::string("Ctrl+Alt+A") : aiRevSc) + ")"));
    m_aiCheckBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (!m_host)
        {
            return;
        }
        if (m_aiRunning)
        {
            m_host->CancelAiDesignReview();
        }
        else
        {
            m_host->TriggerAiDesignReview(m_aiScope);
        }
    });
    m_buttons.push_back(m_aiCheckBtn);
    actionRow->Add(m_aiCheckBtn, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(actionRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(7));

    // 3. Filter & Search Card
    m_filterCard   = new MacCardPanel(this, 8);
    auto* cardBox  = new wxBoxSizer(wxVERTICAL);

    m_sourceSeg = new MacSegmentedControl(
        m_filterCard, wxID_ANY,
        {
            {MacIconId::None, wxString::FromUTF8("全部"), wxString::FromUTF8("全部检查来源")},
            {MacIconId::None, wxString::FromUTF8("ERC"), wxString::FromUTF8("原理图 ERC")},
            {MacIconId::None, wxString::FromUTF8("DRC"), wxString::FromUTF8("PCB DRC")},
            {MacIconId::None, wxString::FromUTF8("AI"), wxString::FromUTF8("AI 设计审查")},
            {MacIconId::None, wxString::FromUTF8("导入"), wxString::FromUTF8("外部导入诊断")},
        });
    m_sourceSeg->SetSegmentMetricsDip(44, 24);
    m_sourceSeg->SetOnChanged([this](int) { RefreshFromBoard(); });
    cardBox->Add(m_sourceSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    auto* filterRow = new wxBoxSizer(wxHORIZONTAL);
    m_searchIcon    = new FilterIconCtrl(m_filterCard, m_themeMode);
    filterRow->Add(m_searchIcon, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(4));

    m_filterDebounceTimer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (!IsBeingDeleted())
            RefreshFromBoard();
    }, m_filterDebounceTimer.GetId());

    m_searchInput = new wxTextCtrl(m_filterCard, wxID_ANY, wxEmptyString,
                                   wxDefaultPosition, wxSize(FromDIP(64), -1), wxBORDER_NONE);
    LixteenSetWindowFontRole(m_searchInput, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    m_searchInput->SetHint(wxString::FromUTF8("过滤规则或位号…"));
    m_searchInput->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
        m_filterDebounceTimer.StartOnce(120);
    });
    filterRow->Add(m_searchInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_severityBtn = new MacToolbarButton(
        m_filterCard, wxID_ANY, wxString::FromUTF8("级别"),
        MacIconId::FilterFunnel, MacButtonVariant::Capsule);
    m_severityBtn->SetUseParentBg(true);
    m_severityBtn->SetMinHeightDip(23);
    m_severityBtn->SetHasDropdown(true);
    m_severityBtn->SetToolTip(wxString::FromUTF8("按严重级别过滤"));
    m_severityBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onSeverityDropdown(); });
    m_buttons.push_back(m_severityBtn);
    filterRow->Add(m_severityBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));

    m_collapseAllBtn = new MacToolbarButton(
        m_filterCard, wxID_ANY, wxString::FromUTF8("折叠"),
        MacIconId::None, MacButtonVariant::Ghost);
    m_collapseAllBtn->SetUseParentBg(true);
    m_collapseAllBtn->SetMinHeightDip(23);
    m_collapseAllBtn->SetToolTip(wxString::FromUTF8("一键折叠或展开全部规则分组"));
    m_collapseAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        const bool allCollapsed =
            !m_groups.empty() && m_collapsedKeys.size() >= m_groups.size();
        CollapseAllGroups(!allCollapsed);
    });
    m_buttons.push_back(m_collapseAllBtn);
    filterRow->Add(m_collapseAllBtn, 0, wxALIGN_CENTER_VERTICAL);

    cardBox->Add(filterRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(5));
    m_filterCard->SetSizer(cardBox);
    root->Add(m_filterCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(7));

    // 4. Grouped Virtualized Inspector List
    m_groupList = new GroupedCheckListBox(this, this);
    root->Add(m_groupList, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(7));

    // 5. Multi-line Detail Card
    m_detailCard = new DetailCardCtrl(this);
    root->Add(m_detailCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    // 6. Stepper Footer
    auto* footerRow = new wxBoxSizer(wxHORIZONTAL);
    m_prevBtn       = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("◀ 上条"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_prevBtn->SetUseParentBg(true);
    m_prevBtn->SetMinHeightDip(25);
    m_prevBtn->SetToolTip(wxString::FromUTF8("定位上一条违规"));
    m_prevBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { (void)StepSelection(-1); });
    m_buttons.push_back(m_prevBtn);
    footerRow->Add(m_prevBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_nextBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("下条 ▶"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_nextBtn->SetUseParentBg(true);
    m_nextBtn->SetMinHeightDip(25);
    m_nextBtn->SetToolTip(wxString::FromUTF8("定位下一条违规"));
    m_nextBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { (void)StepSelection(1); });
    m_buttons.push_back(m_nextBtn);
    footerRow->Add(m_nextBtn, 0, wxALIGN_CENTER_VERTICAL);

    footerRow->AddStretchSpacer(1);

    m_exportBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("导出"),
        MacIconId::None, MacButtonVariant::Ghost);
    m_exportBtn->SetUseParentBg(true);
    m_exportBtn->SetMinHeightDip(25);
    m_exportBtn->SetToolTip(wxString::FromUTF8("导出诊断与 AI 审查报告 (Markdown / JSON)"));
    m_exportBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->PromptExportDiagnosticsReport();
        }
    });
    m_buttons.push_back(m_exportBtn);
    footerRow->Add(m_exportBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_clearDrcBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("清DRC"),
        MacIconId::DeleteEraser, MacButtonVariant::DangerSoft);
    m_clearDrcBtn->SetUseParentBg(true);
    m_clearDrcBtn->SetMinHeightDip(25);
    m_clearDrcBtn->SetToolTip(wxString::FromUTF8("一键清除当前 PCB 在线 DRC 标记与列表（支持一键恢复）"));
    m_clearDrcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            std::vector<lixteen::workbench::DiagnosticEntry> drcSnap;
            for (const auto& e : m_host->MessagesBoard().Entries())
            {
                if (e.source == lixteen::workbench::DiagnosticSource::Drc)
                    drcSnap.push_back(e);
            }
            if (!drcSnap.empty())
                m_clearedSnapshot = std::move(drcSnap);
            m_host->ClearPcbOnlineDrc();
            updateActionStates();
            Layout();
        }
    });
    m_buttons.push_back(m_clearDrcBtn);
    footerRow->Add(m_clearDrcBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_undoClearBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("↺ 恢复"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_undoClearBtn->SetUseParentBg(true);
    m_undoClearBtn->SetSemanticTint(MacSemanticTint::Blue);
    m_undoClearBtn->SetMinHeightDip(25);
    m_undoClearBtn->SetToolTip(wxString::FromUTF8("恢复上次清空的检查与审查结果"));
    m_undoClearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { RestoreClearedSnapshot(); });
    m_undoClearBtn->Hide();
    m_buttons.push_back(m_undoClearBtn);
    footerRow->Add(m_undoClearBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_clearBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("清空"),
        MacIconId::None, MacButtonVariant::Ghost);
    m_clearBtn->SetUseParentBg(true);
    m_clearBtn->SetMinHeightDip(25);
    m_clearBtn->SetToolTip(wxString::FromUTF8("清空当前筛选分类的检查结果（全部模式下带确认保护与一键恢复）"));
    m_clearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onClearClicked(); });
    m_buttons.push_back(m_clearBtn);
    footerRow->Add(m_clearBtn, 0, wxALIGN_CENTER_VERTICAL);

    root->Add(footerRow, 0, wxEXPAND | wxALL, FromDIP(8));

    SetSizer(root);
    Bind(wxEVT_SIZE, [this](wxSizeEvent& aEvt)
    {
        aEvt.Skip();
        const int curW = GetClientSize().x;
        if (curW > 40 && std::abs(curW - m_lastResponsiveW) >= 6)
        {
            m_lastResponsiveW = curW;
            updateResponsiveWidthLayout(curW, false);
        }
    });
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        updateResponsiveWidthLayout(GetClientSize().x, true);
    });
    ApplyTheme(m_host ? m_host->IsDarkWorkbenchTheme() : true);
}

void LIXTEEN_CHECK_INSPECTOR_PANE::updateResponsiveWidthLayout(int aWidthPx, bool aForce)
{
    const int availW = (aWidthPx > 40) ? aWidthPx : GetClientSize().x;
    if (availW <= 40)
    {
        return;
    }

    const int t1 = FromDIP(LixteenScaleUiDip(335));
    const int t2 = FromDIP(LixteenScaleUiDip(265));
    const int nextTier = (availW < t2) ? 2 : (availW < t1 ? 1 : 0);
    if (!aForce && nextTier == m_responsiveTier)
    {
        return;
    }
    m_responsiveTier = nextTier;

    auto setLbl = [](MacToolbarButton* aBtn, const wxString& aLbl) -> bool
    {
        if (aBtn && aBtn->GetLabel() != aLbl)
        {
            aBtn->SetLabel(aLbl);
            return true;
        }
        return false;
    };

    bool changed = false;
    if (m_runBothBtn)
    {
        changed |= setLbl(m_runBothBtn, wxString::FromUTF8(nextTier >= 1 ? "全查" : "ERC+DRC"));
    }
    if (m_runErcBtn)
    {
        const bool isSch = (m_editorContext == EditorCheckContext::SchematicErc);
        changed |= setLbl(m_runErcBtn, wxString::FromUTF8((isSch && nextTier == 0) ? "运行 ERC" : "ERC"));
    }
    if (m_drcConfigBtn)
    {
        changed |= setLbl(m_drcConfigBtn, wxString::FromUTF8(nextTier >= 1 ? "项" : "检查项..."));
    }
    if (m_runDrcBtn)
    {
        const bool isPcb = (m_editorContext == EditorCheckContext::PcbDrc);
        changed |= setLbl(m_runDrcBtn, wxString::FromUTF8((isPcb && nextTier == 0) ? "运行 DRC" : "DRC"));
    }
    if (m_aiScopeBtn)
    {
        std::string sc = std::string(lixteen::ai::ReviewScopeShortLabelZh(m_aiScope));
        if (nextTier >= 1)
        {
            const std::string pfx = "范围: ";
            if (sc.rfind(pfx, 0) == 0)
            {
                sc = sc.substr(pfx.size());
            }
        }
        changed |= setLbl(m_aiScopeBtn, wxString::FromUTF8(sc));
    }
    if (m_aiCheckBtn)
    {
        changed |= setLbl(m_aiCheckBtn, wxString::FromUTF8(
                              m_aiRunning ? "取消" : (nextTier >= 1 ? "AI" : "AI审查")));
    }
    if (m_prevBtn)
    {
        changed |= setLbl(m_prevBtn, wxString::FromUTF8(nextTier >= 1 ? "◀" : "◀ 上条"));
    }
    if (m_nextBtn)
    {
        changed |= setLbl(m_nextBtn, wxString::FromUTF8(nextTier >= 1 ? "▶" : "下条 ▶"));
    }
    if (m_clearDrcBtn)
    {
        changed |= setLbl(m_clearDrcBtn, nextTier >= 1 ? wxString() : wxString::FromUTF8("清DRC"));
    }
    if (m_exportBtn)
    {
        changed |= setLbl(m_exportBtn, wxString::FromUTF8(nextTier >= 2 ? "导" : "导出"));
    }
    if (m_undoClearBtn)
    {
        changed |= setLbl(m_undoClearBtn, wxString::FromUTF8(nextTier >= 2 ? "↺" : "↺ 恢复"));
    }
    if (m_clearBtn)
    {
        changed |= setLbl(m_clearBtn, wxString::FromUTF8(nextTier >= 2 ? "清" : "清空"));
    }
    if (m_sourceSeg)
    {
        m_sourceSeg->SetSegmentMetricsDip(nextTier >= 2 ? 32 : (nextTier == 1 ? 38 : 44), 24);
        changed = true;
    }
    if (changed)
    {
        Layout();
        Refresh(false);
    }
}

std::string LIXTEEN_CHECK_INSPECTOR_PANE::itemIdentityKey(
    const lixteen::workbench::DiagnosticEntry& aEntry)
{
    return std::to_string(static_cast<int>(aEntry.source)) + "|" +
           aEntry.code + "|" + aEntry.target.item_uuid + "|" +
           aEntry.title + "|" + aEntry.location;
}

void LIXTEEN_CHECK_INSPECTOR_PANE::MarkChecksExecuted()
{
    m_hasRunOnce = true;
}

void LIXTEEN_CHECK_INSPECTOR_PANE::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    m_themeMode = LixteenGetActiveThemeMode();
    const MacThemePalette pal = GetMacPalette(m_themeMode);

    SetBackgroundColour(pal.chromeBg);
    for (MacToolbarButton* b : m_buttons)
    {
        if (b)
        {
            b->ApplyTheme(aDark);
        }
    }
    if (m_filterCard)
    {
        m_filterCard->SetBackgroundColour(pal.surfaceBg);
        m_filterCard->SetCardColours(pal.surfaceBg, pal.hairline);
    }
    if (m_sourceSeg)
    {
        m_sourceSeg->ApplyTheme(aDark);
    }
    if (m_searchIcon)
    {
        m_searchIcon->ApplyMode(m_themeMode);
    }
    if (m_searchInput)
    {
        m_searchInput->SetBackgroundColour(pal.surfaceBg);
        m_searchInput->SetForegroundColour(pal.textPrimary);
        m_searchInput->Refresh();
    }
    if (m_groupList)
    {
        m_groupList->ApplyMode(m_themeMode);
    }
    updateActionStates();
    updateResponsiveWidthLayout(GetClientSize().x, true);
    Refresh();
}

void LIXTEEN_CHECK_INSPECTOR_PANE::SetAiReviewScope(lixteen::ai::AiReviewScope aScope)
{
    m_aiScope = aScope;
    updateResponsiveWidthLayout(GetClientSize().x, true);
    Layout();
}

void LIXTEEN_CHECK_INSPECTOR_PANE::SetAiReviewRunning(bool aRunning, const wxString& aBannerText)
{
    m_aiRunning    = aRunning;
    m_aiBannerText = aBannerText;
    if (aRunning)
    {
        m_hasRunOnce = true;
    }
    if (m_aiCheckBtn)
    {
        m_aiCheckBtn->SetVariant(aRunning ? MacButtonVariant::DangerSoft
                                          : MacButtonVariant::Capsule);
        m_aiCheckBtn->SetSemanticTint(aRunning ? MacSemanticTint::Red
                                               : MacSemanticTint::None);
    }
    updateActionStates();
    updateResponsiveWidthLayout(GetClientSize().x, true);
    Layout();
}

void LIXTEEN_CHECK_INSPECTOR_PANE::SetEditorCheckContext(EditorCheckContext aContext)
{
    if (m_editorContext == aContext && m_sourceSeg)
    {
        return;
    }
    m_editorContext = aContext;

    const bool isSch = (aContext == EditorCheckContext::SchematicErc);
    const bool isPcb = (aContext == EditorCheckContext::PcbDrc);
    const bool isAll = (aContext == EditorCheckContext::All);

    if (m_runBothBtn)
    {
        m_runBothBtn->Show(isAll);
    }
    if (m_runErcBtn)
    {
        m_runErcBtn->Show(isSch || isAll);
        if (isSch)
        {
            m_runErcBtn->SetLabel(wxString::FromUTF8("运行 ERC"));
            m_runErcBtn->SetIcon(MacIconId::RuleCheck);
            m_runErcBtn->SetVariant(MacButtonVariant::QuickChip);
            m_runErcBtn->SetSemanticTint(MacSemanticTint::Green);
        }
        else
        {
            m_runErcBtn->SetLabel(wxString::FromUTF8("ERC"));
            m_runErcBtn->SetIcon(MacIconId::None);
            m_runErcBtn->SetVariant(MacButtonVariant::Ghost);
            m_runErcBtn->SetSemanticTint(MacSemanticTint::None);
        }
    }
    if (m_drcConfigBtn)
    {
        m_drcConfigBtn->Show(isPcb || isAll);
    }
    if (m_runDrcBtn)
    {
        m_runDrcBtn->Show(isPcb || isAll);
        if (isPcb)
        {
            m_runDrcBtn->SetLabel(wxString::FromUTF8("运行 DRC"));
            m_runDrcBtn->SetIcon(MacIconId::RuleCheck);
            m_runDrcBtn->SetVariant(MacButtonVariant::QuickChip);
            m_runDrcBtn->SetSemanticTint(MacSemanticTint::Green);
        }
        else
        {
            m_runDrcBtn->SetLabel(wxString::FromUTF8("DRC"));
            m_runDrcBtn->SetIcon(MacIconId::None);
            m_runDrcBtn->SetVariant(MacButtonVariant::Ghost);
            m_runDrcBtn->SetSemanticTint(MacSemanticTint::None);
        }
    }
    if (m_clearDrcBtn)
    {
        m_clearDrcBtn->Show(isPcb || isAll);
    }

    if (m_sourceSeg)
    {
        if (isSch)
        {
            m_sourceSeg->SetSegments(
                {
                    {MacIconId::None, wxString::FromUTF8("全部"), wxString::FromUTF8("原理图 ERC 与审查结果")},
                    {MacIconId::None, wxString::FromUTF8("ERC"), wxString::FromUTF8("原理图电气规则检查 (ERC)")},
                    {MacIconId::None, wxString::FromUTF8("AI"), wxString::FromUTF8("AI 设计审查")},
                    {MacIconId::None, wxString::FromUTF8("导入"), wxString::FromUTF8("外部导入诊断")},
                },
                0);
        }
        else if (isPcb)
        {
            m_sourceSeg->SetSegments(
                {
                    {MacIconId::None, wxString::FromUTF8("全部"), wxString::FromUTF8("PCB DRC 与审查结果")},
                    {MacIconId::None, wxString::FromUTF8("DRC"), wxString::FromUTF8("PCB 设计规则检查 (DRC)")},
                    {MacIconId::None, wxString::FromUTF8("AI"), wxString::FromUTF8("AI 设计审查")},
                    {MacIconId::None, wxString::FromUTF8("导入"), wxString::FromUTF8("外部导入诊断")},
                },
                0);
        }
        else
        {
            m_sourceSeg->SetSegments(
                {
                    {MacIconId::None, wxString::FromUTF8("全部"), wxString::FromUTF8("全部检查来源")},
                    {MacIconId::None, wxString::FromUTF8("ERC"), wxString::FromUTF8("原理图 ERC")},
                    {MacIconId::None, wxString::FromUTF8("DRC"), wxString::FromUTF8("PCB DRC")},
                    {MacIconId::None, wxString::FromUTF8("AI"), wxString::FromUTF8("AI 设计审查")},
                    {MacIconId::None, wxString::FromUTF8("导入"), wxString::FromUTF8("外部导入诊断")},
                },
                0);
        }
    }

    updateResponsiveWidthLayout(GetClientSize().x, true);
    RefreshFromBoard();
}

lixteen::workbench::DiagnosticCounts LIXTEEN_CHECK_INSPECTOR_PANE::ScopedCounts() const
{
    lixteen::workbench::DiagnosticCounts counts;
    if (!m_host)
    {
        return counts;
    }

    using Src = lixteen::workbench::DiagnosticSource;
    using Sev = lixteen::workbench::DiagnosticSeverity;
    for (const auto& entry : m_host->MessagesBoard().Entries())
    {
        if (entry.source == Src::System)
        {
            continue;
        }
        if (m_editorContext == EditorCheckContext::SchematicErc && entry.source == Src::Drc)
        {
            continue;
        }
        if (m_editorContext == EditorCheckContext::PcbDrc && entry.source == Src::Erc)
        {
            continue;
        }
        ++counts.total;
        switch (entry.severity)
        {
            case Sev::Error:
                ++counts.errors;
                break;
            case Sev::Warning:
                ++counts.warnings;
                break;
            case Sev::Unconnected:
                ++counts.unconnected;
                break;
            case Sev::Info:
            default:
                ++counts.info;
                break;
        }
    }
    return counts;
}

void LIXTEEN_CHECK_INSPECTOR_PANE::SetSourceFilterSelection(int aSelection)
{
    if (!m_sourceSeg || aSelection < 0)
    {
        return;
    }
    // Map legacy 5-slot source indices (0=All, 1=ERC, 2=DRC, 3=AI, 4=Import)
    // onto context-scoped 4-slot segment controls cleanly.
    int mapped = aSelection;
    if (m_editorContext == EditorCheckContext::SchematicErc)
    {
        if (aSelection == 2)
            mapped = 0;  // DRC excluded on schematic -> All
        else if (aSelection == 3)
            mapped = 2;  // AI
        else if (aSelection == 4)
            mapped = 3;  // Import
    }
    else if (m_editorContext == EditorCheckContext::PcbDrc)
    {
        if (aSelection == 1)
            mapped = 0;  // ERC excluded on PCB -> All
        else if (aSelection == 2)
            mapped = 1;  // DRC
        else if (aSelection == 3)
            mapped = 2;  // AI
        else if (aSelection == 4)
            mapped = 3;  // Import
    }
    if (mapped < m_sourceSeg->GetSegmentCount())
    {
        m_sourceSeg->SetSelectedIndex(mapped);
        RefreshFromBoard();
    }
}

void LIXTEEN_CHECK_INSPECTOR_PANE::RefreshFromBoard()
{
    if (!m_host)
    {
        return;
    }

    std::string preferredKey;
    if (const auto* cur = selectedEntry())
    {
        preferredKey = itemIdentityKey(*cur);
    }

    const std::optional<lixteen::workbench::DiagnosticSource> srcFilter = activeSourceFilter();

    std::optional<lixteen::workbench::DiagnosticSeverity> sevFilter;
    switch (m_sevFilter)
    {
        case 1:
            sevFilter = lixteen::workbench::DiagnosticSeverity::Error;
            break;
        case 2:
            sevFilter = lixteen::workbench::DiagnosticSeverity::Warning;
            break;
        case 3:
            sevFilter = lixteen::workbench::DiagnosticSeverity::Unconnected;
            break;
        case 4:
            sevFilter = lixteen::workbench::DiagnosticSeverity::Info;
            break;
        default:
            break;
    }

    const std::string query = m_searchInput ? Utf8FromWx(m_searchInput->GetValue()) : std::string();
    m_groups                = lixteen::workbench::GroupInspectionDiagnostics(
        m_host->MessagesBoard(), srcFilter, sevFilter, query);

    if (m_editorContext == EditorCheckContext::SchematicErc)
    {
        m_groups.erase(
            std::remove_if(m_groups.begin(), m_groups.end(),
                           [](const auto& aGrp)
                           { return aGrp.source == lixteen::workbench::DiagnosticSource::Drc; }),
            m_groups.end());
    }
    else if (m_editorContext == EditorCheckContext::PcbDrc)
    {
        m_groups.erase(
            std::remove_if(m_groups.begin(), m_groups.end(),
                           [](const auto& aGrp)
                           { return aGrp.source == lixteen::workbench::DiagnosticSource::Erc; }),
            m_groups.end());
    }

    m_displayedViolationCount = 0;
    for (const auto& grp : m_groups)
    {
        m_displayedViolationCount += static_cast<int>(grp.items.size());
    }

    rebuildVisibleRows(preferredKey);
    updateActionStates();
    Layout();
}

void LIXTEEN_CHECK_INSPECTOR_PANE::rebuildVisibleRows(const std::string& aPreferredItemKey)
{
    m_rows.clear();
    int restoreSel = wxNOT_FOUND;

    for (size_t gi = 0; gi < m_groups.size(); ++gi)
    {
        const auto& grp = m_groups[gi];
        m_rows.push_back(VisibleRow{true, gi, 0});
        if (m_collapsedKeys.find(grp.group_key) != m_collapsedKeys.end())
        {
            continue;
        }
        for (size_t ii = 0; ii < grp.items.size(); ++ii)
        {
            if (restoreSel == wxNOT_FOUND && !aPreferredItemKey.empty() &&
                itemIdentityKey(grp.items[ii]) == aPreferredItemKey)
            {
                restoreSel = static_cast<int>(m_rows.size());
            }
            m_rows.push_back(VisibleRow{false, gi, ii});
        }
    }

    if (m_groupList)
    {
        m_groupList->SyncRows();
        if (restoreSel != wxNOT_FOUND)
        {
            m_groupList->SetSelection(restoreSel);
        }
        else
        {
            int firstItem = wxNOT_FOUND;
            for (size_t r = 0; r < m_rows.size(); ++r)
            {
                if (!m_rows[r].is_group)
                {
                    firstItem = static_cast<int>(r);
                    break;
                }
            }
            m_groupList->SetSelection(firstItem);
        }
    }
}

bool LIXTEEN_CHECK_INSPECTOR_PANE::isDrcScopeActive() const
{
    if (m_editorContext == EditorCheckContext::PcbDrc)
    {
        return true;
    }
    if (m_editorContext == EditorCheckContext::All && m_sourceSeg)
    {
        return m_sourceSeg->GetSelectedIndex() == 2;  // Explicit DRC tab in All mode
    }
    return false;
}

std::string LIXTEEN_CHECK_INSPECTOR_PANE::buildCompactDrcCoverageNote() const
{
    if (!m_host || !isDrcScopeActive())
    {
        return {};
    }
    const auto&  prof  = m_host->GetPcbDrcProfile();
    const auto&  items = lixteen::pcb::GetDrcCheckItems();
    const size_t total = items.size();
    const size_t en    = lixteen::pcb::CountEnabledDrcItems(prof);
    if (en >= total)
    {
        return "已检 " + std::to_string(en) + "/" + std::to_string(total) + " 项";
    }

    std::vector<std::string> unchecked;
    for (const auto& it : items)
    {
        if (it.is_sch_parity && !prof.IsItemEnabled(it.id))
            unchecked.push_back(it.label_zh);
    }
    for (const auto& it : items)
    {
        if (!it.is_sch_parity && !prof.IsItemEnabled(it.id))
            unchecked.push_back(it.label_zh);
    }

    std::string note = "已检 " + std::to_string(en) + "/" + std::to_string(total) + " 项（未检：";
    const size_t showCnt = std::min<size_t>(2, unchecked.size());
    for (size_t i = 0; i < showCnt; ++i)
    {
        if (i > 0)
            note += "、";
        note += unchecked[i];
    }
    if (unchecked.size() > showCnt)
    {
        note += " 等 " + std::to_string(unchecked.size()) + " 项";
    }
    note += "）";
    return note;
}

void LIXTEEN_CHECK_INSPECTOR_PANE::updateActionStates()
{
    const auto allCounts = ScopedCounts();
    if (allCounts.total > 0)
    {
        m_hasRunOnce = true;
    }

    const bool        drcScope         = (m_host != nullptr) && isDrcScopeActive();
    const std::string compactDrcCov    = drcScope ? buildCompactDrcCoverageNote() : std::string();
    const std::string fullDrcCov       = drcScope
                                             ? lixteen::pcb::FormatDrcCoverageSummary(m_host->GetPcbDrcProfile())
                                             : std::string();
    const bool        drcMissingParity = drcScope &&
                                         !lixteen::pcb::IsDrcSchematicParityEnabled(m_host->GetPcbDrcProfile());

    if (m_drcConfigBtn && m_host)
    {
        const std::string tip = "配置本次要执行的 PCB DRC 检查项 · " +
                                lixteen::pcb::FormatDrcCoverageSummary(m_host->GetPcbDrcProfile());
        m_drcConfigBtn->SetToolTip(wxString::FromUTF8(tip));
    }

    if (m_alertBanner)
    {
        m_alertBanner->SetSummary(allCounts, m_hasRunOnce, m_aiRunning, m_themeMode,
                                  m_editorContext, m_aiBannerText,
                                  wxString::FromUTF8(compactDrcCov), drcMissingParity);
        if (drcScope)
        {
            m_alertBanner->SetToolTip(wxString::FromUTF8(fullDrcCov));
        }
        else
        {
            m_alertBanner->UnsetToolTip();
        }
    }

    if (m_collapseAllBtn)
    {
        const bool allCollapsed =
            !m_groups.empty() && m_collapsedKeys.size() >= m_groups.size();
        m_collapseAllBtn->SetLabel(wxString::FromUTF8(allCollapsed ? "展开" : "折叠"));
    }

    if (m_undoClearBtn)
    {
        const bool hasSnap = !m_clearedSnapshot.empty();
        if (m_undoClearBtn->IsShown() != hasSnap)
        {
            m_undoClearBtn->Show(hasSnap);
            Layout();
        }
        if (hasSnap)
        {
            m_undoClearBtn->SetToolTip(wxString::FromUTF8(
                "恢复上次清空的 " + std::to_string(m_clearedSnapshot.size()) + " 条检查结果"));
        }
    }

    if (m_detailCard)
    {
        if (const auto* sel = selectedEntry())
        {
            m_detailCard->SetEntry(*sel, m_themeMode);
        }
        else
        {
            wxString idleHint;
            if (drcScope && m_hasRunOnce && !fullDrcCov.empty())
            {
                idleHint = wxString::FromUTF8(fullDrcCov + " · 点击上方「检查项...」可调整或开启投产全检");
            }
            m_detailCard->SetEntry(std::nullopt, m_themeMode, idleHint);
        }
    }
}

const lixteen::workbench::DiagnosticEntry* LIXTEEN_CHECK_INSPECTOR_PANE::selectedEntry() const
{
    if (!m_groupList)
    {
        return nullptr;
    }
    const int sel = m_groupList->GetSelection();
    if (sel == wxNOT_FOUND || sel < 0 || static_cast<size_t>(sel) >= m_rows.size())
    {
        return nullptr;
    }
    const VisibleRow& row = m_rows[static_cast<size_t>(sel)];
    if (row.is_group || row.group_idx >= m_groups.size() ||
        row.item_idx >= m_groups[row.group_idx].items.size())
    {
        return nullptr;
    }
    return &m_groups[row.group_idx].items[row.item_idx];
}

void LIXTEEN_CHECK_INSPECTOR_PANE::onSeverityDropdown()
{
    if (!m_severityBtn)
    {
        return;
    }
    static const char* kLabels[] = {
        "全部级别",
        "仅看错误",
        "仅看警告",
        "仅看未连接",
        "仅看 AI / 提示",
    };
    static const char* kShortBtn[] = {
        "级别",
        "错误",
        "警告",
        "未连",
        "提示",
    };

    std::vector<LixteenMenuEntry> items;
    {
        LixteenMenuEntry hdr;
        hdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
        hdr.label = wxString::FromUTF8("按严重级别筛选");
        hdr.tint  = MacSemanticTint::Amber;
        items.push_back(std::move(hdr));
    }
    for (int i = 0; i < 5; ++i)
    {
        LixteenMenuEntry ent;
        ent.kind      = LixteenMenuEntry::Kind::Action;
        ent.label     = wxString::FromUTF8(kLabels[i]);
        ent.checkable = true;
        ent.checked   = (m_sevFilter == i);
        ent.radio     = true;
        ent.action    = [this, i]()
        {
            m_sevFilter = i;
            if (m_severityBtn)
            {
                m_severityBtn->SetLabel(wxString::FromUTF8(kShortBtn[i]));
            }
            RefreshFromBoard();
        };
        items.push_back(std::move(ent));
    }
    ShowLixteenPopupMenu(m_severityBtn, items);
}

void LIXTEEN_CHECK_INSPECTOR_PANE::onAiScopeDropdown()
{
    if (!m_aiScopeBtn)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    {
        LixteenMenuEntry hdr;
        hdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
        hdr.label = wxString::FromUTF8("AI 审查图纸范围");
        items.push_back(std::move(hdr));
    }
    auto addOpt = [&](lixteen::ai::AiReviewScope scope, const char* label, const char* hint)
    {
        LixteenMenuEntry e;
        e.kind         = LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(label);
        e.shortcutHint = wxString::FromUTF8(hint);
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (m_aiScope == scope);
        e.action       = [this, scope]() { SetAiReviewScope(scope); };
        items.push_back(std::move(e));
    };
    addOpt(lixteen::ai::AiReviewScope::AutoStage, "自动按设计进度判断", "默认推荐");
    addOpt(lixteen::ai::AiReviewScope::SchematicOnly, "仅审查原理图 (忽略未画 PCB)", "仅 ERC/原理图");
    addOpt(lixteen::ai::AiReviewScope::PcbOnly, "仅审查 PCB 布局与布线", "仅 DRC/PCB");
    addOpt(lixteen::ai::AiReviewScope::FullProject, "审查全部（原理图 + PCB）", "联合审查");
    ShowLixteenPopupMenu(m_aiScopeBtn, items);
}

void LIXTEEN_CHECK_INSPECTOR_PANE::onRowActivated(int aRow, bool aNavigate)
{
    (void)aRow;
    updateActionStates();
    if (aNavigate && m_host)
    {
        if (const auto* entry = selectedEntry())
        {
            m_host->NavigateToDiagnostic(*entry);
        }
    }
}

void LIXTEEN_CHECK_INSPECTOR_PANE::toggleGroupAtRow(size_t aRow)
{
    if (aRow >= m_rows.size() || !m_rows[aRow].is_group)
    {
        return;
    }
    const size_t gi = m_rows[aRow].group_idx;
    if (gi >= m_groups.size())
    {
        return;
    }
    const std::string key = m_groups[gi].group_key;
    if (m_collapsedKeys.find(key) != m_collapsedKeys.end())
    {
        m_collapsedKeys.erase(key);
    }
    else
    {
        m_collapsedKeys.insert(key);
    }

    std::string preferred;
    if (const auto* cur = selectedEntry())
    {
        preferred = itemIdentityKey(*cur);
    }
    rebuildVisibleRows(preferred);
    updateActionStates();
}

void LIXTEEN_CHECK_INSPECTOR_PANE::CollapseAllGroups(bool aCollapse)
{
    m_collapsedKeys.clear();
    if (aCollapse)
    {
        for (const auto& grp : m_groups)
        {
            m_collapsedKeys.insert(grp.group_key);
        }
    }
    std::string preferred;
    if (const auto* cur = selectedEntry())
    {
        preferred = itemIdentityKey(*cur);
    }
    rebuildVisibleRows(preferred);
    updateActionStates();
}

bool LIXTEEN_CHECK_INSPECTOR_PANE::StepSelection(int aDelta)
{
    if (!m_groupList || m_groups.empty() || aDelta == 0)
    {
        return false;
    }

    // Collect global flattened violation coordinates across all groups (expanding target if needed)
    struct ItemCoord
    {
        size_t gi;
        size_t ii;
        std::string key;
    };
    std::vector<ItemCoord> flat;
    for (size_t gi = 0; gi < m_groups.size(); ++gi)
    {
        for (size_t ii = 0; ii < m_groups[gi].items.size(); ++ii)
        {
            flat.push_back({gi, ii, itemIdentityKey(m_groups[gi].items[ii])});
        }
    }
    if (flat.empty())
    {
        return false;
    }

    int curFlatIdx = -1;
    if (const auto* cur = selectedEntry())
    {
        const std::string curKey = itemIdentityKey(*cur);
        for (size_t k = 0; k < flat.size(); ++k)
        {
            if (flat[k].key == curKey)
            {
                curFlatIdx = static_cast<int>(k);
                break;
            }
        }
    }

    int targetIdx = 0;
    if (curFlatIdx < 0)
    {
        targetIdx = (aDelta > 0) ? 0 : static_cast<int>(flat.size() - 1);
    }
    else
    {
        const int n = static_cast<int>(flat.size());
        targetIdx   = (curFlatIdx + (aDelta > 0 ? 1 : -1) + n) % n;
    }

    const ItemCoord& chosen = flat[static_cast<size_t>(targetIdx)];
    m_collapsedKeys.erase(m_groups[chosen.gi].group_key);
    rebuildVisibleRows(chosen.key);

    const int newSel = m_groupList->GetSelection();
    if (newSel != wxNOT_FOUND)
    {
        m_groupList->ScrollToRow(static_cast<size_t>(newSel));
    }
    onRowActivated(newSel, true);
    return true;
}

int LIXTEEN_CHECK_INSPECTOR_PANE::DisplayedViolationCount() const
{
    return m_displayedViolationCount;
}

int LIXTEEN_CHECK_INSPECTOR_PANE::VisibleGroupCount() const
{
    return static_cast<int>(m_groups.size());
}

std::optional<lixteen::workbench::DiagnosticSource>
LIXTEEN_CHECK_INSPECTOR_PANE::activeSourceFilter() const
{
    const int srcSel = m_sourceSeg ? m_sourceSeg->GetSelectedIndex() : 0;
    if (m_editorContext == EditorCheckContext::SchematicErc)
    {
        switch (srcSel)
        {
            case 1:  return lixteen::workbench::DiagnosticSource::Erc;
            case 2:  return lixteen::workbench::DiagnosticSource::AiCheck;
            case 3:  return lixteen::workbench::DiagnosticSource::Import;
            default: return std::nullopt;
        }
    }
    if (m_editorContext == EditorCheckContext::PcbDrc)
    {
        switch (srcSel)
        {
            case 1:  return lixteen::workbench::DiagnosticSource::Drc;
            case 2:  return lixteen::workbench::DiagnosticSource::AiCheck;
            case 3:  return lixteen::workbench::DiagnosticSource::Import;
            default: return std::nullopt;
        }
    }
    switch (srcSel)
    {
        case 1:  return lixteen::workbench::DiagnosticSource::Erc;
        case 2:  return lixteen::workbench::DiagnosticSource::Drc;
        case 3:  return lixteen::workbench::DiagnosticSource::AiCheck;
        case 4:  return lixteen::workbench::DiagnosticSource::Import;
        default: return std::nullopt;
    }
}

void LIXTEEN_CHECK_INSPECTOR_PANE::onClearClicked()
{
    if (!m_host)
    {
        return;
    }

    using Src = lixteen::workbench::DiagnosticSource;
    const std::optional<Src> srcFilter = activeSourceFilter();

    std::vector<lixteen::workbench::DiagnosticEntry> toClear;
    for (const auto& entry : m_host->MessagesBoard().Entries())
    {
        if (entry.source == Src::System)
            continue;
        if (srcFilter.has_value())
        {
            if (entry.source == *srcFilter)
                toClear.push_back(entry);
        }
        else
        {
            if (m_editorContext == EditorCheckContext::SchematicErc && entry.source == Src::Drc)
                continue;
            if (m_editorContext == EditorCheckContext::PcbDrc && entry.source == Src::Erc)
                continue;
            toClear.push_back(entry);
        }
    }

    if (toClear.empty())
    {
        return;
    }

    // When "全部" tab is active and entries > 0, require Sequoia rounded-card confirmation
    if (!srcFilter.has_value())
    {
        SequoiaActionDialogSpec spec;
        spec.title           = "确认清空检查结果";
        spec.message         = "即将清空当前列表中全部 " + std::to_string(toClear.size())
                               + " 条检查与审查结果。\n清空后仍可点击底部「↺ 恢复」一键找回上次结果。";
        spec.icon            = SequoiaDialogIcon::Warning;
        spec.primary_label   = "确认清空";
        spec.primary_variant = MacButtonVariant::DangerSoft;
        spec.cancel_label    = "取消";

        const auto res = ShowSequoiaActionDialog(wxGetTopLevelParent(this), spec);
        if (res.action != SequoiaDialogAction::Primary)
        {
            return;
        }
    }

    m_clearedSnapshot = std::move(toClear);

    if (srcFilter.has_value())
    {
        m_host->MessagesBoard().ClearSource(*srcFilter);
        if (*srcFilter == Src::Drc)
        {
            m_host->ClearPcbOnlineDrc();
        }
        else
        {
            m_host->RefreshDiagnosticViews();
        }
    }
    else if (m_editorContext == EditorCheckContext::SchematicErc)
    {
        m_host->MessagesBoard().ClearSource(Src::Erc);
        m_host->MessagesBoard().ClearSource(Src::AiCheck);
        m_host->MessagesBoard().ClearSource(Src::Import);
        m_host->RefreshDiagnosticViews();
    }
    else if (m_editorContext == EditorCheckContext::PcbDrc)
    {
        m_host->MessagesBoard().ClearSource(Src::AiCheck);
        m_host->MessagesBoard().ClearSource(Src::Import);
        m_host->ClearPcbOnlineDrc();
    }
    else
    {
        m_host->ClearInspectionDiagnostics();
    }

    updateActionStates();
    Layout();
}

void LIXTEEN_CHECK_INSPECTOR_PANE::RestoreClearedSnapshot()
{
    if (!m_host || m_clearedSnapshot.empty())
    {
        return;
    }

    std::vector<lixteen::workbench::DiagnosticEntry> snap = std::move(m_clearedSnapshot);
    m_clearedSnapshot.clear();
    for (auto& entry : snap)
    {
        m_host->MessagesBoard().AddEntry(std::move(entry));
    }
    m_host->RefreshDiagnosticViews();
    updateActionStates();
    Layout();
}

}  // namespace lixteen::wb
