#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"
#include "kicad_wb/inspectors/rigid_flex_inspector_section.h"
#include "kicad_wb/inspectors/pcb_page_inspector_section.h"
#include "kicad_wb/inspectors/text_typography_controls.h"
#include <wx/datetime.h>

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{
wxColour ParseHexColorOr(const std::string& aHex, const wxColour& aFallback)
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

std::string FormatCompactCount(int aVal)
{
    if (aVal >= 10000)
    {
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%.1fk", static_cast<double>(aVal) / 1000.0);
        return std::string(buf);
    }
    return std::to_string(aVal);
}

std::string LocalizeSingleBoardToken(std::string_view aPart)
{
    const std::string trimmed = TrimAsciiCopy(aPart);
    const std::string low     = LowerAscii(trimmed);
    if (low.empty() || low == "not specified" || low == "none" || low == "unspecified" ||
        low == "fr4" || low == "fr-4")
    {
        return "FR-4";
    }
    if (low == "green")
        return "绿油";
    if (low == "black")
        return "黑油";
    if (low == "red")
        return "红油";
    if (low == "blue")
        return "蓝油";
    if (low == "white")
        return "白油";
    if (low == "yellow")
        return "黄油";
    if (low == "purple")
        return "紫油";
    if (low.find("hasl") != std::string::npos && low.find("lead-free") != std::string::npos)
        return "无铅喷锡";
    if (low.find("hasl") != std::string::npos)
        return "有铅喷锡";
    if (low.find("enepig") != std::string::npos)
        return "化镍钯金";
    if (low.find("enig") != std::string::npos)
        return "沉金 ENIG";
    if (low.find("osp") != std::string::npos)
        return "OSP 工艺";
    if (low.find("immersion tin") != std::string::npos || low == "tin")
        return "沉锡";
    if (low.find("immersion silver") != std::string::npos || low == "silver")
        return "沉银";
    if (low.find("hard gold") != std::string::npos)
        return "镀硬金";

    // Replace any embedded case-insensitive "not specified" substring defensively
    std::string out = trimmed;
    for (;;)
    {
        const std::string curLow = LowerAscii(out);
        const size_t      pos    = curLow.find("not specified");
        if (pos == std::string::npos)
            break;
        out.replace(pos, 13, "FR-4");
    }
    return out;
}

std::string LocalizeBoardMaterialOrFinish(const std::string& aRaw)
{
    const std::string trimmed = TrimAsciiCopy(aRaw);
    if (trimmed.empty())
        return "FR-4";

    static constexpr std::string_view kSep = " · ";
    std::vector<std::string>          parts;
    size_t                            start = 0;
    while (start <= trimmed.size())
    {
        const size_t pos = trimmed.find(kSep, start);
        const std::string seg = (pos == std::string::npos)
                                    ? trimmed.substr(start)
                                    : trimmed.substr(start, pos - start);
        const std::string loc = LocalizeSingleBoardToken(seg);
        if (!loc.empty() && std::find(parts.begin(), parts.end(), loc) == parts.end())
        {
            parts.push_back(loc);
        }
        if (pos == std::string::npos)
            break;
        start = pos + kSep.size();
    }
    if (parts.empty())
        return "FR-4";

    std::string joined;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0)
            joined += " · ";
        joined += parts[i];
    }
    return joined;
}

enum class MetricTone
{
    Default = 0,
    Success,
    Warning,
    Accent,
};

// Crisp Apple Sequoia 2-column sub-metric tile (label / bold value / secondary subtext)
class BoardMetricTile final : public wxPanel
{
public:
    BoardMetricTile(wxWindow* aParent, const std::string& aLabel)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_label(wxString::FromUTF8(aLabel))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        syncMetrics();
        Bind(wxEVT_PAINT, &BoardMetricTile::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt) {
            aEvt.Skip();
            m_cachedH = 0;
            syncMetrics();
            Refresh(false);
        });
    }

    void SetMetric(const std::string& aValue, const std::string& aSub, MetricTone aTone = MetricTone::Default)
    {
        const wxString wv = wxString::FromUTF8(aValue);
        const wxString ws = wxString::FromUTF8(aSub);
        if (m_value != wv || m_sub != ws || m_tone != aTone)
        {
            m_value = wv;
            m_sub   = ws;
            m_tone  = aTone;
            Refresh(false);
        }
    }

    void ApplyTheme(bool /*aDark*/)
    {
        syncMetrics();
        Refresh(false);
    }

private:
    void syncMetrics()
    {
        const int dpi100     = FromDIP(100);
        const int fontTenths = LixteenGetUiFontTenths();
        if (m_cachedH > 0 && m_cachedDpi100 == dpi100 && m_cachedFontTenths == fontTenths &&
            GetMinSize().y == m_cachedH && GetMaxSize().y == m_cachedH)
        {
            return;
        }

        const wxFont lblF = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5);
        const wxFont valF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.0);
        const wxFont subF = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5);

        wxClientDC     dc(this);
        const wxString sample = wxString::FromUTF8("器件 09Ag²");
        int            w = 0, lh = 0, vh = 0, sh = 0;
        dc.SetFont(lblF);
        dc.GetTextExtent(sample, &w, &lh);
        dc.SetFont(valF);
        dc.GetTextExtent(sample, &w, &vh);
        dc.SetFont(subF);
        dc.GetTextExtent(sample, &w, &sh);

        const int padTop = FromDIP(7);
        const int gap1   = FromDIP(2);
        const int gap2   = FromDIP(3);
        const int padBot = FromDIP(8);
        const int h      = std::max(FromDIP(LixteenScaleUiDip(76)),
                                    padTop + lh + gap1 + vh + gap2 + sh + padBot);

        m_cachedDpi100     = dpi100;
        m_cachedFontTenths = fontTenths;
        m_cachedH          = h;
        applyHeightIfNeeded(h);
    }

    void applyHeightIfNeeded(int aH)
    {
        if (GetMinSize().y != aH || GetMaxSize().y != aH)
        {
            m_cachedH = aH;
            SetMinSize(wxSize(FromDIP(64), aH));
            SetMaxSize(wxSize(-1, aH));
            InvalidateBestSize();
            if (!m_relayoutQueued)
            {
                m_relayoutQueued = true;
                CallAfter([this]() {
                    m_relayoutQueued = false;
                    RelayoutInspectorAncestors(this);
                });
            }
        }
    }

    void onPaint(wxPaintEvent&)
    {
        syncMetrics();
        wxAutoBufferedPaintDC        dc(this);
        const wxSize                 sz = GetClientSize();
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();

        dc.SetBrush(wxBrush(c.cardBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
        if (sz.x <= 12 || sz.y <= 12) return;

        wxColour tileBg  = c.inputBg;
        wxColour tileBdr = c.inputBorder;
        wxColour valFg   = c.textPrimary;
        wxColour subFg   = c.textSecondary;

        if (m_tone == MetricTone::Success)
        {
            tileBg  = c.dark ? wxColour(18, 52, 37) : (c.mode == LIXTEEN_THEME_MODE::EYECARE ? wxColour(220, 240, 224) : wxColour(236, 253, 245));
            tileBdr = c.dark ? wxColour(34, 118, 82) : wxColour(167, 243, 208);
            valFg   = c.dark ? wxColour(110, 231, 183) : wxColour(5, 122, 85);
            subFg   = c.dark ? wxColour(134, 239, 172) : wxColour(16, 128, 92);
        }
        else if (m_tone == MetricTone::Warning)
        {
            tileBg  = c.lockActiveBg;
            tileBdr = c.lockActiveBorder;
            valFg   = c.lockActiveFg;
            subFg   = c.lockActiveFg;
        }
        else if (m_tone == MetricTone::Accent)
        {
            valFg = c.softBlueFg;
        }

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(wxBrush(tileBg));
                gc->SetPen(wxPen(tileBdr, 1.0));
                gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(7));
            }
        }

        const int padX = FromDIP(8);
        const int maxW = std::max(FromDIP(24), sz.x - padX * 2);

        const wxFont lblF = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5);
        const wxFont subF = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5);

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);

        dc.SetFont(lblF);
        dc.SetTextForeground(c.textSecondary);
        int lw = 0, lh = 0;
        const wxString drawLbl = wxControl::Ellipsize(m_label, dc, wxELLIPSIZE_END, maxW);
        dc.GetTextExtent(drawLbl, &lw, &lh);
        const int y1 = FromDIP(7);
        dc.DrawText(drawLbl, padX, y1);

        // Auto-step down bold value font slightly when a wide dimension (e.g. 241.3×190.5 mm) exceeds column width
        const wxString rawVal = m_value.IsEmpty() ? wxString(wxS("-")) : m_value;
        wxFont         valF   = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.0);
        int            vw = 0, vh = 0;
        for (double delta : {0.0, -0.5, -1.0, -1.5})
        {
            valF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, delta);
            dc.SetFont(valF);
            dc.GetTextExtent(rawVal, &vw, &vh);
            if (vw <= maxW) break;
        }
        dc.SetTextForeground(valFg);
        const wxString drawVal = (vw <= maxW) ? rawVal : wxControl::Ellipsize(rawVal, dc, wxELLIPSIZE_END, maxW);
        const int y2 = y1 + lh + FromDIP(2);
        dc.DrawText(drawVal, padX, y2);

        int sh = 0;
        const int y3 = y2 + vh + FromDIP(3);
        if (!m_sub.IsEmpty())
        {
            dc.SetFont(subF);
            dc.SetTextForeground(subFg);
            int sw = 0;
            const wxString drawSub = wxControl::Ellipsize(m_sub, dc, wxELLIPSIZE_END, maxW);
            dc.GetTextExtent(drawSub, &sw, &sh);
            dc.DrawText(drawSub, padX, y3);
        }
        else
        {
            dc.SetFont(subF);
            int sw = 0;
            dc.GetTextExtent(wxString::FromUTF8("Ag"), &sw, &sh);
        }

        // Self-heal tile height against actual painted font metrics (zero bottom clipping at any DPI/font size)
        const int neededH = y3 + sh + FromDIP(8);
        if (neededH > GetMinSize().y || sz.y < neededH)
        {
            applyHeightIfNeeded(neededH);
        }
    }

    wxString   m_label;
    wxString   m_value            = wxS("-");
    wxString   m_sub;
    MetricTone m_tone             = MetricTone::Default;
    int        m_cachedDpi100     = 0;
    int        m_cachedFontTenths = 0;
    int        m_cachedH          = 0;
    bool       m_relayoutQueued   = false;
};

// Crisp current-active-layer bar with real copper layer color swatch
class BoardActiveLayerBar final : public wxPanel
{
public:
    explicit BoardActiveLayerBar(wxWindow* aParent)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        syncMetrics();
        Bind(wxEVT_PAINT, &BoardActiveLayerBar::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetActiveLayer(const std::string& aName, const std::string& aHexColor)
    {
        const wxString wn = wxString::FromUTF8(aName.empty() ? "Top" : aName);
        const wxColour wc = ParseHexColorOr(aHexColor, wxColour(200, 52, 52));
        if (m_layerName != wn || m_layerColor != wc)
        {
            m_layerName  = wn;
            m_layerColor = wc;
            Refresh(false);
        }
    }

    void ApplyTheme(bool /*aDark*/)
    {
        syncMetrics();
        Refresh(false);
    }

private:
    void syncMetrics()
    {
        wxClientDC dc(this);
        dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        int w = 0, th = 0;
        dc.GetTextExtent(wxString::FromUTF8("当前活动层 Top"), &w, &th);
        const int h = std::max(FromDIP(LixteenScaleUiDip(32)), th + FromDIP(12));
        if (GetMinSize().y != h || GetMaxSize().y != h)
        {
            SetMinSize(wxSize(FromDIP(80), h));
            SetMaxSize(wxSize(-1, h));
            InvalidateBestSize();
            CallAfter([this]() { RelayoutInspectorAncestors(this); });
        }
    }

    void onPaint(wxPaintEvent&)
    {
        syncMetrics();
        wxAutoBufferedPaintDC        dc(this);
        const wxSize                 sz = GetClientSize();
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();

        dc.SetBrush(wxBrush(c.cardBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
        if (sz.x <= 16 || sz.y <= 12) return;

        const wxFont lblF = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0);
        const wxFont valF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5);

        const int padX = FromDIP(9);
        const wxString leftTxt = wxString::FromUTF8("当前活动层");
        dc.SetFont(lblF);
        int lw = 0, lh = 0;
        dc.GetTextExtent(leftTxt, &lw, &lh);

        const int dotSz = FromDIP(9);
        const int dotGap = FromDIP(6);
        const int maxValW = std::max(FromDIP(28), sz.x - padX * 2 - lw - dotSz - dotGap - FromDIP(10));
        dc.SetFont(valF);
        const wxString drawVal = wxControl::Ellipsize(m_layerName, dc, wxELLIPSIZE_END, maxValW);
        int vw = 0, vh = 0;
        dc.GetTextExtent(drawVal, &vw, &vh);

        const int valX = sz.x - padX - vw;
        const int dotX = valX - dotGap - dotSz;

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(wxBrush(c.inputBg));
                gc->SetPen(wxPen(c.inputBorder, 1.0));
                gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(7));

                gc->SetBrush(wxBrush(m_layerColor));
                gc->SetPen(wxPen(wxColour(0, 0, 0, c.dark ? 90 : 40), 0.8));
                gc->DrawEllipse(dotX, (sz.y - dotSz) * 0.5, dotSz, dotSz);
            }
        }

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetFont(lblF);
        dc.SetTextForeground(c.textSecondary);
        dc.DrawText(leftTxt, padX, (sz.y - lh) / 2);

        dc.SetFont(valF);
        dc.SetTextForeground(c.textPrimary);
        dc.DrawText(drawVal, valX, (sz.y - vh) / 2);
    }

    wxString m_layerName  = wxS("Top");
    wxColour m_layerColor = wxColour(200, 52, 52);
};

// Sleek Sequoia routing-completion progress bar with header & percentage
class BoardRoutingProgressBar final : public wxPanel
{
public:
    explicit BoardRoutingProgressBar(wxWindow* aParent)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        syncMetrics();
        Bind(wxEVT_PAINT, &BoardRoutingProgressBar::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetProgress(int aTotalNets, int aUnroutedNets, int aUnroutedAirwires, bool aHasCopperConnections)
    {
        double pct = 0.0;
        if (aTotalNets > 0 && aHasCopperConnections)
        {
            const int routed = std::max(0, aTotalNets - std::max(0, aUnroutedNets));
            pct = std::clamp(100.0 * static_cast<double>(routed) / static_cast<double>(aTotalNets),
                             0.0, 100.0);
            if ((aUnroutedNets > 0 || aUnroutedAirwires > 0) && pct >= 99.95)
            {
                pct = 99.9;
            }
        }
        if (m_totalNets != aTotalNets || m_unroutedNets != aUnroutedNets ||
            m_unroutedAirwires != aUnroutedAirwires || m_hasCopper != aHasCopperConnections ||
            std::abs(m_pct - pct) > 0.05)
        {
            m_totalNets        = aTotalNets;
            m_unroutedNets     = aUnroutedNets;
            m_unroutedAirwires = aUnroutedAirwires;
            m_hasCopper        = aHasCopperConnections;
            m_pct              = pct;
            Refresh(false);
        }
    }

    void ApplyTheme(bool /*aDark*/)
    {
        syncMetrics();
        Refresh(false);
    }

private:
    void syncMetrics()
    {
        wxClientDC dc(this);
        dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
        int w = 0, th = 0;
        dc.GetTextExtent(wxString::FromUTF8("布通 100%"), &w, &th);
        const int h = std::max(FromDIP(LixteenScaleUiDip(30)), th + FromDIP(12));
        if (GetMinSize().y != h || GetMaxSize().y != h)
        {
            SetMinSize(wxSize(FromDIP(80), h));
            SetMaxSize(wxSize(-1, h));
            InvalidateBestSize();
            CallAfter([this]() { RelayoutInspectorAncestors(this); });
        }
    }

    void onPaint(wxPaintEvent&)
    {
        syncMetrics();
        wxAutoBufferedPaintDC        dc(this);
        const wxSize                 sz = GetClientSize();
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();

        dc.SetBrush(wxBrush(c.cardBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
        if (sz.x <= 16 || sz.y <= 12) return;

        const bool hasPendingAirwires = (m_unroutedNets > 0 || m_unroutedAirwires > 0);
        const bool noEffectiveRouting = (m_totalNets <= 0) || (!m_hasCopper && !hasPendingAirwires);
        const bool allDone            = (!noEffectiveRouting && m_hasCopper && !hasPendingAirwires);
        const wxColour barFill = allDone
                                     ? (c.dark ? wxColour(52, 211, 153) : wxColour(16, 185, 129))
                                     : (c.dark ? wxColour(59, 130, 246) : wxColour(0, 113, 227));
        const wxColour trackBg = c.dark ? wxColour(42, 49, 63) : wxColour(226, 232, 240);

        const wxFont titleF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0);
        const wxFont pctF   = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0);

        const wxString leftLbl = wxString::FromUTF8("器件与网络连通性");
        char pbuf[48]{};
        if (m_totalNets <= 0)
            std::snprintf(pbuf, sizeof(pbuf), "待连线");
        else if (noEffectiveRouting)
            std::snprintf(pbuf, sizeof(pbuf), "待连线");
        else if (allDone)
            std::snprintf(pbuf, sizeof(pbuf), "布通 100%%");
        else if (!m_hasCopper)
            std::snprintf(pbuf, sizeof(pbuf), "待布线 0%%");
        else
            std::snprintf(pbuf, sizeof(pbuf), "布通 %.1f%%", m_pct);
        const wxString rightLbl = wxString::FromUTF8(pbuf);

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetFont(pctF);
        int rw = 0, rh = 0;
        dc.GetTextExtent(rightLbl, &rw, &rh);
        const wxColour rightFg = noEffectiveRouting
                                     ? c.textSecondary
                                     : (allDone
                                            ? (c.dark ? wxColour(110, 231, 183) : wxColour(5, 122, 85))
                                            : c.softBlueFg);
        dc.SetTextForeground(rightFg);
        dc.DrawText(rightLbl, std::max(0, sz.x - rw), 0);

        dc.SetFont(titleF);
        dc.SetTextForeground(c.textPrimary);
        const wxString drawL = wxControl::Ellipsize(leftLbl, dc, wxELLIPSIZE_END, std::max(FromDIP(40), sz.x - rw - FromDIP(8)));
        dc.DrawText(drawL, 0, 0);

        const double barH = FromDIP(5);
        const double barY = sz.y - barH - FromDIP(1);
        const double fillW = noEffectiveRouting ? 0.0 : std::max(0.0, static_cast<double>(sz.x) * (m_pct / 100.0));
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(wxBrush(trackBg));
            gc->DrawRoundedRectangle(0, barY, sz.x, barH, barH * 0.5);
            if (fillW > 1.0)
            {
                gc->SetBrush(wxBrush(barFill));
                gc->DrawRoundedRectangle(0, barY, std::max(barH, fillW), barH, barH * 0.5);
            }
        }
    }

    int    m_totalNets        = 0;
    int    m_unroutedNets     = 0;
    int    m_unroutedAirwires = 0;
    bool   m_hasCopper        = false;
    double m_pct              = 0.0;
};

// Lightweight custom-painted copper stackup list (zero flicker from 2L to 32L)
class BoardStackupList final : public wxPanel
{
public:
    struct LayerRow
    {
        wxString name;
        wxString role;
        wxString thickLabel;
        wxColour color;
        bool     isActive = false;
    };

    explicit BoardStackupList(wxWindow* aParent)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        syncMetrics();
        Bind(wxEVT_PAINT, &BoardStackupList::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetLayers(const nlohmann::json& aArr)
    {
        std::vector<LayerRow> next;
        if (aArr.is_array())
        {
            next.reserve(aArr.size());
            for (const auto& item : aArr)
            {
                if (!item.is_object()) continue;
                LayerRow r;
                std::string rawName = item.value("name", std::string("-"));
                std::string rawRole = item.value("role", std::string("信号层"));
                if (LowerAscii(TrimAsciiCopy(rawName)) == "not specified")
                    rawName = "FR-4";
                if (LowerAscii(TrimAsciiCopy(rawRole)) == "not specified")
                    rawRole = "FR-4";
                if (item.contains("material") && item["material"].is_string())
                {
                    const std::string matLoc = LocalizeBoardMaterialOrFinish(item["material"].get<std::string>());
                    if (!matLoc.empty() && rawRole.find(matLoc) == std::string::npos)
                        rawRole += " · " + matLoc;
                }
                r.name     = wxString::FromUTF8(rawName);
                r.role     = wxString::FromUTF8(rawRole);
                r.color    = ParseHexColorOr(item.value("color", std::string()), wxColour(200, 52, 52));
                r.isActive = item.value("is_active", false);
                const double mm = item.value("thickness_mm", 0.035);
                const double oz = mm / 0.035;
                char tbuf[32]{};
                if (std::abs(oz - 1.0) < 0.12)
                    std::snprintf(tbuf, sizeof(tbuf), "1oz · %.0fμm", mm * 1000.0);
                else if (std::abs(oz - 0.5) < 0.08)
                    std::snprintf(tbuf, sizeof(tbuf), "0.5oz · %.0fμm", mm * 1000.0);
                else if (std::abs(oz - 2.0) < 0.15)
                    std::snprintf(tbuf, sizeof(tbuf), "2oz · %.0fμm", mm * 1000.0);
                else
                    std::snprintf(tbuf, sizeof(tbuf), "%.0fμm", mm * 1000.0);
                r.thickLabel = wxString::FromUTF8(tbuf);
                next.push_back(std::move(r));
            }
        }
        m_rows = std::move(next);
        syncMetrics();
        Refresh(false);
    }

    void ApplyTheme(bool /*aDark*/)
    {
        syncMetrics();
        Refresh(false);
    }

private:
    int rowHeightPx() const { return FromDIP(LixteenScaleUiDip(24)); }

    void syncMetrics()
    {
        const int count = std::max(1, static_cast<int>(m_rows.size()));
        const int h     = count * rowHeightPx() + std::max(0, count - 1) * FromDIP(3) + FromDIP(2);
        if (GetMinSize().y != h || GetMaxSize().y != h)
        {
            SetMinSize(wxSize(FromDIP(80), h));
            SetMaxSize(wxSize(-1, h));
            InvalidateBestSize();
        }
    }

    void onPaint(wxPaintEvent&)
    {
        syncMetrics();
        wxAutoBufferedPaintDC        dc(this);
        const wxSize                 sz = GetClientSize();
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();

        dc.SetBrush(wxBrush(c.cardBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
        if (sz.x <= 16 || sz.y <= 12) return;

        const wxFont nameF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0);
        const wxFont metaF = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5);

        if (m_rows.empty())
        {
            dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
            dc.SetFont(metaF);
            dc.SetTextForeground(c.textSecondary);
            dc.DrawText(wxString::FromUTF8("暂无层叠铜箔记录"), FromDIP(4), FromDIP(4));
            return;
        }

        const int rowH  = rowHeightPx();
        const int gapY  = FromDIP(3);
        const int padX  = FromDIP(7);
        const int dotSz = FromDIP(8);

        int y = 0;
        for (const auto& r : m_rows)
        {
            const wxRect rowRc(0, y, sz.x, rowH);
            {
                std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
                if (gc)
                {
                    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                    if (r.isActive)
                    {
                        gc->SetBrush(wxBrush(c.softBlueBg));
                        gc->SetPen(wxPen(c.softBlueBorder, 1.0));
                    }
                    else
                    {
                        gc->SetBrush(wxBrush(c.inputBg));
                        gc->SetPen(wxPen(c.inputBorder, 0.8));
                    }
                    gc->DrawRoundedRectangle(rowRc.x + 0.5, rowRc.y + 0.5,
                                             rowRc.width - 1.0, rowRc.height - 1.0, FromDIP(5));

                    gc->SetBrush(wxBrush(r.color));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(rowRc.x + padX, rowRc.y + (rowH - dotSz) * 0.5,
                                             dotSz, dotSz, FromDIP(2));
                }
            }

            dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
            dc.SetFont(metaF);
            int tw = 0, th = 0;
            dc.GetTextExtent(r.thickLabel, &tw, &th);
            const int thickX = std::max(padX + dotSz, rowRc.GetRight() - padX - tw);
            dc.SetTextForeground(r.isActive ? c.softBlueFg : c.textSecondary);
            dc.DrawText(r.thickLabel, thickX, rowRc.y + (rowH - th) / 2);

            const int nameX = rowRc.x + padX + dotSz + FromDIP(6);
            int roleW = 0, roleH = 0;
            dc.GetTextExtent(r.role, &roleW, &roleH);
            const bool showRole = (thickX - nameX > FromDIP(88));
            const int roleX = thickX - roleW - FromDIP(8);
            if (showRole && roleX > nameX + FromDIP(36))
            {
                dc.SetTextForeground(c.textSecondary);
                dc.DrawText(r.role, roleX, rowRc.y + (rowH - roleH) / 2);
            }

            const int maxNameW = std::max(FromDIP(24), (showRole ? roleX : thickX) - nameX - FromDIP(6));
            dc.SetFont(nameF);
            dc.SetTextForeground(r.isActive ? c.softBlueFg : c.textPrimary);
            int nw = 0, nh = 0;
            const wxString drawName = wxControl::Ellipsize(r.name, dc, wxELLIPSIZE_END, maxNameW);
            dc.GetTextExtent(drawName, &nw, &nh);
            dc.DrawText(drawName, nameX, rowRc.y + (rowH - nh) / 2);

            y += rowH + gapY;
        }
    }

    std::vector<LayerRow> m_rows;
};

class MultiAlignBarImpl final : public LIXTEEN_MULTI_ALIGN_BAR
{
public:
    MultiAlignBarImpl(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer)
        : LIXTEEN_MULTI_ALIGN_BAR(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        // ---- PCB Board Overview (shown when selCount == 0; scrollable Sequoia multi-column cards) ----
        m_idleScroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                            wxNO_BORDER | wxVSCROLL | wxCLIP_CHILDREN);
        SetupSequoiaVerticalScroll(m_idleScroll);
        auto* ovSz = new wxBoxSizer(wxVERTICAL);

        m_idleHeader = new SequoiaInspectorHeader(m_idleScroll, "PCB 板卡总览", "0 选中");
        ovSz->Add(m_idleHeader, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        // Card 1: Board Size, Thickness & Active Layer
        m_sizeCard = new MacCardPanel(m_idleScroll, 10);
        auto* sCardSz = new wxBoxSizer(wxVERTICAL);
        m_sizeSecLbl = new wxStaticText(m_sizeCard, wxID_ANY, wxString::FromUTF8("板卡尺寸与当前层"),
                                        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        sCardSz->Add(m_sizeSecLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* szRow = new wxBoxSizer(wxVERTICAL);
        m_tileSize  = new BoardMetricTile(m_sizeCard, "板框尺寸");
        m_tileThick = new BoardMetricTile(m_sizeCard, "板卡厚度");
        m_metricTiles.push_back(m_tileSize);
        m_metricTiles.push_back(m_tileThick);
        szRow->Add(m_tileSize, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
        szRow->Add(m_tileThick, 0, wxEXPAND);
        sCardSz->Add(szRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        m_activeLayerBar = new BoardActiveLayerBar(m_sizeCard);
        sCardSz->Add(m_activeLayerBar, 0, wxEXPAND);

        auto* sCardPad = new wxBoxSizer(wxVERTICAL);
        sCardPad->Add(sCardSz, 1, wxEXPAND | wxALL, FromDIP(9));
        m_sizeCard->SetSizer(sCardPad);
        ovSz->Add(m_sizeCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        // Card 2: Components & Net Connectivity
        m_connCard = new MacCardPanel(m_idleScroll, 10);
        auto* connSz = new wxBoxSizer(wxVERTICAL);
        m_routingBar = new BoardRoutingProgressBar(m_connCard);
        connSz->Add(m_routingBar, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        auto* rowA = new wxBoxSizer(wxHORIZONTAL);
        m_tileFp   = new BoardMetricTile(m_connCard, "器件数量");
        m_tileNets = new BoardMetricTile(m_connCard, "网络数量");
        m_metricTiles.push_back(m_tileFp);
        m_metricTiles.push_back(m_tileNets);
        rowA->Add(m_tileFp, 1, wxRIGHT, FromDIP(6));
        rowA->Add(m_tileNets, 1);
        connSz->Add(rowA, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* rowB     = new wxBoxSizer(wxHORIZONTAL);
        m_tileUnrouted = new BoardMetricTile(m_connCard, "未连接网络");
        m_tileVias     = new BoardMetricTile(m_connCard, "过孔 / 走线");
        m_metricTiles.push_back(m_tileUnrouted);
        m_metricTiles.push_back(m_tileVias);
        rowB->Add(m_tileUnrouted, 1, wxRIGHT, FromDIP(6));
        rowB->Add(m_tileVias, 1);
        connSz->Add(rowB, 0, wxEXPAND);

        auto* connPad = new wxBoxSizer(wxVERTICAL);
        connPad->Add(connSz, 1, wxEXPAND | wxALL, FromDIP(9));
        m_connCard->SetSizer(connPad);
        ovSz->Add(m_connCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        // Card 3: Collapsible Layer Stackup (DEFAULT COLLAPSED per user confirmation #1)
        m_stackupHdr = new InspectorSectionHeader(
            m_idleScroll, "层叠结构", m_dark, false,
            [this](bool aExp) {
                ToggleInspectorSectionSmooth(m_idleScroll, this, m_stackupCard, aExp);
            });
        ovSz->Add(m_stackupHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        m_stackupCard = new MacCardPanel(m_idleScroll, 10);
        auto* stPad = new wxBoxSizer(wxVERTICAL);
        m_stackupList = new BoardStackupList(m_stackupCard);
        stPad->Add(m_stackupList, 0, wxEXPAND | wxALL, FromDIP(8));
        m_stackupCard->SetSizer(stPad);
        m_stackupCard->Hide();
        ovSz->Add(m_stackupCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));

        // Card 4: Collapsible Rigid-Flex / FPC / Stiffeners & 3D Bend Section
        m_flexSection = new RigidFlexInspectorSection(
            m_idleScroll, m_host, m_ownerPlayer, m_dark,
            [this]() {
                wxWindowUpdateLocker lock(this);
                RefreshSequoiaVerticalScroll(m_idleScroll);
                Layout();
            });
        ovSz->Add(m_flexSection, 0, wxEXPAND);

        // Card 5: Collapsible PCB Page Size & Adaptive Title Block Section (1:1 Parity with Schematic)
        m_pageSection = new PcbPageInspectorSection(
            m_idleScroll, m_host, m_ownerPlayer, m_dark,
            [this]() {
                wxWindowUpdateLocker lock(this);
                RefreshSequoiaVerticalScroll(m_idleScroll);
                Layout();
            });
        ovSz->Add(m_pageSection, 0, wxEXPAND);

        // Quick board actions (neutral Capsule at rest so they never look falsely pressed/selected)
        auto* actRow = new wxBoxSizer(wxHORIZONTAL);
        auto* setupBtn = new MacToolbarButton(m_idleScroll, wxID_ANY, wxString::FromUTF8("层叠与板框设置"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        setupBtn->SetMinHeightDip(28);
        setupBtn->SetFlexibleWidth(true, 68);
        setupBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { sendAlignOp("board_setup"); });
        m_ovBtns.push_back(setupBtn);

        auto* drcBtn = new MacToolbarButton(m_idleScroll, wxID_ANY, wxString::FromUTF8("运行 DRC 检查"),
                                            MacIconId::RuleCheck, MacButtonVariant::Capsule);
        drcBtn->SetMinHeightDip(28);
        drcBtn->SetFlexibleWidth(true, 68);
        drcBtn->SetToolTip(wxString::FromUTF8("打开 PCB DRC 检查项配置，运行完毕自动同步到左侧检查栏"));
        drcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_host) m_host->OpenPcbDrcConfigDialog();
        });
        m_ovBtns.push_back(drcBtn);

        actRow->Add(setupBtn, 1, wxRIGHT, FromDIP(6));
        actRow->Add(drcBtn, 1);
        ovSz->Add(actRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(8));

        m_idleScroll->SetSizer(ovSz);
        m_idleScroll->Hide();
        root->Add(m_idleScroll, 1, wxEXPAND);

        // ---- Multi-Select Summary & Batch Operations Card (shown when selCount >= 2 or single non-comp) ----
        m_card = new MacCardPanel(this, 10);
        auto* cSz = new wxBoxSizer(wxVERTICAL);

        auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
        m_hdrLbl = new wxStaticText(m_card, wxID_ANY, wxString::FromUTF8("多选汇总与批量操作"),
                                    wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_hdrLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD);
        hdrRow->Add(m_hdrLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        auto* clrBtn = new MacToolbarButton(m_card, wxID_ANY, wxString::FromUTF8("取消全选"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        clrBtn->SetMinHeightDip(22);
        clrBtn->SetFlexibleWidth(false);
        clrBtn->SetToolTip(wxString::FromUTF8("清空当前选择 (Esc)"));
        clrBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { sendAlignOp("clear_selection"); });
        m_btns.push_back(clrBtn);
        hdrRow->Add(clrBtn, 0, wxALIGN_CENTER_VERTICAL);
        cSz->Add(hdrRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        m_breakdownLbl = new wxStaticText(m_card, wxID_ANY, wxEmptyString,
                                          wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_breakdownLbl, LIXTEEN_FONT_ROLE::CAPTION);
        m_breakdownLbl->Hide();
        cSz->Add(m_breakdownLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* cmdRow = new wxBoxSizer(wxHORIZONTAL);
        m_cmdInput = MakeRoundedInput(m_card, m_dark, "快捷平移: mx 1 / my -2 / ix 10mil", [this]() {
            runMoveCmd();
        }, 44);
        auto* runBtn = new MacToolbarButton(m_card, wxID_ANY, wxString::FromUTF8("执行"),
                                            MacIconId::None, MacButtonVariant::PrimaryAccent);
        runBtn->SetMinHeightDip(22);
        runBtn->SetFlexibleWidth(false);
        runBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { runMoveCmd(); });
        m_btns.push_back(runBtn);
        cmdRow->Add(m_cmdInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        cmdRow->Add(runBtn, 0, wxALIGN_CENTER_VERTICAL);
        cSz->Add(cmdRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        struct AlignBtnSpec { const char* label; const char* op; MacIconId icon; };
        auto addRow = [&](std::initializer_list<AlignBtnSpec> btns) {
            auto* r = new wxBoxSizer(wxHORIZONTAL);
            int idx = 0;
            for (const auto& sp : btns)
            {
                auto* b = new MacToolbarButton(m_card, wxID_ANY, wxString::FromUTF8(sp.label),
                                               sp.icon, MacButtonVariant::Capsule);
                b->SetMinHeightDip(24);
                b->SetFlexibleWidth(true, 42);
                b->Bind(wxEVT_BUTTON, [this, op = std::string(sp.op)](wxCommandEvent&) {
                    sendAlignOp(op);
                });
                m_btns.push_back(b);
                r->Add(b, 1, idx > 0 ? wxLEFT : 0, FromDIP(3));
                ++idx;
            }
            cSz->Add(r, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        };

        addRow({{"左对齐", "left", MacIconId::AlignLeft},
                {"水平居中", "center_x", MacIconId::AlignCenterH},
                {"右对齐", "right", MacIconId::AlignRight}});
        addRow({{"顶对齐", "top", MacIconId::AlignTop},
                {"垂直居中", "center_y", MacIconId::AlignCenterV},
                {"底对齐", "bottom", MacIconId::AlignBottom}});
        addRow({{"水平等距", "dist_h_ctr", MacIconId::DistributeH},
                {"垂直等距", "dist_v_ctr", MacIconId::DistributeV}});
        addRow({{"翻转层 F", "flip", MacIconId::None},
                {"锁定/解锁", "toggle_lock", MacIconId::None}});

        auto* pRow = new wxBoxSizer(wxHORIZONTAL);
        m_pitchInput = MakeRoundedInput(m_card, m_dark, "间距 mm", []() {}, 38);
        SetRoundedInputTextProgrammatic(m_pitchInput, wxS("1.0"));
        auto* phBtn = new MacToolbarButton(m_card, wxID_ANY, wxString::FromUTF8("定距横排"),
                                           MacIconId::DistributeH, MacButtonVariant::Capsule);
        phBtn->SetMinHeightDip(24);
        phBtn->SetFlexibleWidth(false);
        phBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { sendPitchOp("pitch_h"); });
        auto* pvBtn = new MacToolbarButton(m_card, wxID_ANY, wxString::FromUTF8("定距竖排"),
                                           MacIconId::DistributeV, MacButtonVariant::Capsule);
        pvBtn->SetMinHeightDip(24);
        pvBtn->SetFlexibleWidth(false);
        pvBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { sendPitchOp("pitch_v"); });
        m_btns.push_back(phBtn);
        m_btns.push_back(pvBtn);
        pRow->Add(m_pitchInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
        pRow->Add(phBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
        pRow->Add(pvBtn, 0, wxALIGN_CENTER_VERTICAL);
        cSz->Add(pRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        addRow({{"坐标移动", "move_exact", MacIconId::MoveExact},
                {"过孔/阵列", "create_array", MacIconId::ArrayPattern},
                {"带网粘贴", "paste_special", MacIconId::PasteSpecial}});

        auto* padSz = new wxBoxSizer(wxVERTICAL);
        padSz->Add(cSz, 1, wxEXPAND | wxALL, FromDIP(7));
        m_card->SetSizer(padSz);
        root->Add(m_card, 0, wxEXPAND | wxALL, FromDIP(6));

        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void SetSelectionCount(int aCount) override
    {
        const bool isIdle = (aCount == 0);
        bool layoutChanged = false;
        if (!m_selCountInit || m_selCount != aCount)
        {
            m_selCountInit = true;
            m_selCount     = aCount;
            if (SetWindowShownIfChanged(m_idleScroll, isIdle)) layoutChanged = true;
            if (SetWindowShownIfChanged(m_card, !isIdle))      layoutChanged = true;
            SetStaticTextIfChanged(m_hdrLbl, wxString::Format(wxString::FromUTF8("多选汇总 · %d 项"), aCount));
            if (layoutChanged)
            {
                wxWindowUpdateLocker lock(this);
                if (isIdle) RefreshSequoiaVerticalScroll(m_idleScroll);
                Layout();
            }
        }
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.is_object()) return;
        const int  cnt      = aState.value("selection_count", 0);
        const bool imperial = (aState.value("unit_system", std::string("metric")) == "imperial");
        SetSelectionCount(cnt);
        bool layoutChanged = false;

        if (cnt == 0 && aState.contains("board_summary") && aState["board_summary"].is_object())
        {
            const auto& bs       = aState["board_summary"];
            const std::string nm = bs.value("name", std::string("PCB 板卡总览"));
            const int cuLayers   = bs.value("copper_layers", 2);
            const double thickMm = bs.value("thickness_mm", 1.6);
            const double bwMm    = bs.value("width_mm", 0.0);
            const double bhMm    = bs.value("height_mm", 0.0);
            const double areaCm2 = bs.value("area_cm2", 0.0);
            const std::string rawFinish   = bs.value("mask_finish", std::string());
            const std::string rawMaterial = bs.value("dielectric", bs.value("material", std::string()));
            std::string       maskFinish  = LocalizeBoardMaterialOrFinish(rawFinish);
            if (!rawMaterial.empty())
            {
                const std::string matZh = LocalizeBoardMaterialOrFinish(rawMaterial);
                if (!matZh.empty() && maskFinish.find(matZh) == std::string::npos)
                    maskFinish = matZh + " · " + maskFinish;
            }

            if (m_idleHeader)
            {
                char badgeBuf[48]{};
                std::snprintf(badgeBuf, sizeof(badgeBuf), "%dL · %.2fmm", cuLayers, thickMm);
                m_idleHeader->SetTitleAndBadge(nm, badgeBuf);
            }

            if (m_tileSize)
            {
                if (bwMm > 0.05 && bhMm > 0.05)
                {
                    char vbuf[64]{};
                    char sbuf[64]{};
                    if (imperial)
                    {
                        std::snprintf(vbuf, sizeof(vbuf), "%.0f×%.0f mil", bwMm / 0.0254, bhMm / 0.0254);
                        std::snprintf(sbuf, sizeof(sbuf), "%.1f×%.1f mm · %.1f cm²", bwMm, bhMm, areaCm2);
                    }
                    else
                    {
                        std::snprintf(vbuf, sizeof(vbuf), "%.1f×%.1f mm", bwMm, bhMm);
                        std::snprintf(sbuf, sizeof(sbuf), "面积 %.1f cm²", areaCm2);
                    }
                    m_tileSize->SetMetric(vbuf, sbuf);
                }
                else
                {
                    m_tileSize->SetMetric("未绘制板框", "请在 Edge.Cuts 绘制");
                }
            }

            if (m_tileThick)
            {
                char vbuf[48]{};
                std::snprintf(vbuf, sizeof(vbuf), "%.2f mm", thickMm);
                m_tileThick->SetMetric(vbuf, std::to_string(cuLayers) + " 层 · " + maskFinish);
            }

            if (m_activeLayerBar)
            {
                m_activeLayerBar->SetActiveLayer(
                    bs.value("active_layer", std::string("Top")),
                    bs.value("active_layer_color", std::string("#C83434")));
            }

            const int fpTotal = bs.value("fp_count", 0);
            const int fpTop   = bs.value("fp_top_count", fpTotal);
            const int fpBot   = bs.value("fp_bot_count", 0);
            if (m_tileFp)
            {
                m_tileFp->SetMetric(
                    std::to_string(fpTotal),
                    "顶 " + std::to_string(fpTop) + " · 底 " + std::to_string(fpBot));
            }

            const int  vias               = bs.value("via_count", 0);
            const int  tracks             = bs.value("track_count", 0);
            const int  zones              = bs.value("zone_count", 0);
            const int  netCount           = bs.value("net_count", 0);
            const int  unroutedNets       = bs.value("unrouted_nets", 0);
            const int  unroutedWires      = bs.value("unrouted_airwires", 0);
            const bool hasCopperConn      = (tracks > 0 || zones > 0 || vias > 0);
            const bool hasPendingAirwires = (unroutedNets > 0 || unroutedWires > 0);
            const bool noEffectiveRouting = (netCount <= 0) || (!hasCopperConn && !hasPendingAirwires);
            const int  routedNets         = hasCopperConn ? std::max(0, netCount - unroutedNets) : 0;

            if (m_routingBar)
            {
                m_routingBar->SetProgress(netCount, unroutedNets, unroutedWires, hasCopperConn);
            }
            if (m_tileNets)
            {
                if (netCount <= 0)
                {
                    m_tileNets->SetMetric(
                        "0",
                        fpTotal > 0 ? "暂无多脚有效连线" : "暂无网络",
                        MetricTone::Default);
                }
                else if (noEffectiveRouting)
                {
                    m_tileNets->SetMetric(
                        std::to_string(netCount),
                        "暂无多脚有效连线",
                        MetricTone::Default);
                }
                else
                {
                    m_tileNets->SetMetric(
                        std::to_string(netCount),
                        "已连通 " + std::to_string(routedNets),
                        MetricTone::Accent);
                }
            }
            if (m_tileUnrouted)
            {
                if (noEffectiveRouting)
                {
                    m_tileUnrouted->SetMetric("待连线", "暂无多脚有效连线", MetricTone::Default);
                }
                else if (hasCopperConn && !hasPendingAirwires)
                {
                    m_tileUnrouted->SetMetric("0 ✓", "全部网络已连通", MetricTone::Success);
                }
                else
                {
                    m_tileUnrouted->SetMetric(
                        std::to_string(unroutedNets) + " 网",
                        std::to_string(unroutedWires) + " 条飞线未连",
                        MetricTone::Warning);
                }
            }

            if (m_tileVias)
            {
                m_tileVias->SetMetric(
                    FormatCompactCount(vias) + " / " + FormatCompactCount(tracks),
                    "覆铜 " + std::to_string(zones) + " 块");
            }

            if (m_stackupHdr)
            {
                m_stackupHdr->SetTitle("层叠结构 · " + std::to_string(cuLayers) + " 层铜箔");
            }
            if (m_stackupList && bs.contains("stackup_layers") && bs["stackup_layers"].is_array())
            {
                const size_t nextCnt = bs["stackup_layers"].size();
                m_stackupList->SetLayers(bs["stackup_layers"]);
                if (nextCnt != m_lastStackupCount)
                {
                    m_lastStackupCount = nextCnt;
                    layoutChanged      = true;
                }
            }
            if (m_flexSection)
            {
                m_flexSection->UpdateFromBoardSummary(bs);
            }
            if (m_pageSection)
            {
                m_pageSection->UpdateFromStateJson(aState);
            }
            if (layoutChanged) RefreshSequoiaVerticalScroll(m_idleScroll);
        }

        if (m_breakdownLbl)
        {
            if (cnt >= 2 && aState.contains("selection_summary") && aState["selection_summary"].is_object())
            {
                const auto& ss = aState["selection_summary"];
                std::string summary;
                auto addPart = [&](const char* aName, const char* aKey) {
                    const int v = ss.value(aKey, 0);
                    if (v > 0)
                    {
                        if (!summary.empty()) summary += "  ·  ";
                        summary += std::string(aName) + " " + std::to_string(v);
                    }
                };
                addPart("封装", "footprints");
                addPart("走线", "tracks");
                addPart("过孔", "vias");
                addPart("焊盘", "pads");
                addPart("铺铜", "zones");
                addPart("文本", "texts");
                addPart("图形", "shapes");
                addPart("其他", "other");
                SetStaticTextIfChanged(m_breakdownLbl, wxString::FromUTF8(summary));
                if (SetWindowShownIfChanged(m_breakdownLbl, !summary.empty())) layoutChanged = true;
            }
            else
            {
                if (SetWindowShownIfChanged(m_breakdownLbl, false)) layoutChanged = true;
            }
        }
        if (layoutChanged) Layout();
    }

    void SetOnToggleNativeRaw(std::function<void(bool)> /*aCb*/) override {}
    void SetNativeRawExpanded(bool /*aExpanded*/) override {}

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        SetBackgroundColour(c.chromeBg);

        if (m_idleScroll) m_idleScroll->SetBackgroundColour(c.chromeBg);
        if (m_idleHeader) m_idleHeader->ApplyTheme(aDark);
        if (m_sizeCard) m_sizeCard->SetCardColours(c.cardBg, c.cardBorder);
        if (m_sizeSecLbl)
        {
            m_sizeSecLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
            m_sizeSecLbl->SetBackgroundColour(c.cardBg);
            m_sizeSecLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_connCard) m_connCard->SetCardColours(c.cardBg, c.cardBorder);
        if (m_activeLayerBar) m_activeLayerBar->ApplyTheme(aDark);
        if (m_routingBar) m_routingBar->ApplyTheme(aDark);
        for (auto* tile : m_metricTiles) if (tile) tile->ApplyTheme(aDark);
        if (m_stackupHdr) m_stackupHdr->ApplyTheme(aDark);
        if (m_stackupCard) m_stackupCard->SetCardColours(c.cardBg, c.cardBorder);
        if (m_stackupList) m_stackupList->ApplyTheme(aDark);
        if (m_flexSection) m_flexSection->ApplyTheme(aDark);
        if (m_pageSection) m_pageSection->ApplyTheme(aDark);
        for (auto* b : m_ovBtns)
        {
            if (b)
            {
                b->SetBackgroundColour(c.chromeBg);
                b->ApplyTheme(aDark);
            }
        }

        if (m_card) m_card->SetCardColours(c.cardBg, c.cardBorder);
        if (m_hdrLbl)
        {
            m_hdrLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
            m_hdrLbl->SetBackgroundColour(c.cardBg);
            m_hdrLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_breakdownLbl)
        {
            m_breakdownLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            m_breakdownLbl->SetBackgroundColour(c.cardBg);
            m_breakdownLbl->SetForegroundColour(c.softBlueFg);
        }
        ApplyRoundedInputTheme(m_cmdInput, aDark);
        ApplyRoundedInputTheme(m_pitchInput, aDark);
        for (auto* b : m_btns)
        {
            if (b)
            {
                b->SetBackgroundColour(c.cardBg);
                b->ApplyTheme(aDark);
            }
        }
        RefreshSequoiaVerticalScroll(m_idleScroll);
        Refresh(false);
    }

private:
    void runMoveCmd()
    {
        if (!m_host || !m_ownerPlayer) return;
        const std::string cmd = TrimAsciiCopy(SafeUtf8(m_cmdInput.ctrl->GetValue()));
        if (cmd.empty()) return;
        SetRoundedInputTextProgrammatic(m_cmdInput, wxEmptyString);
        std::string err;
        m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, {{"target", "move_cmd"}, {"cmd", cmd}}, &err);
        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
    }

    void sendAlignOp(const std::string& aOp)
    {
        if (!m_host || !m_ownerPlayer) return;
        std::string err;
        m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, {{"target", "align"}, {"op", aOp}}, &err);
        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
    }

    void sendPitchOp(const std::string& aOp)
    {
        if (!m_host || !m_ownerPlayer) return;
        double pitchMm = 1.0;
        if (!ParseDoubleFlexible(SafeUtf8(m_pitchInput.ctrl->GetValue()), pitchMm) || pitchMm <= 0.0)
            pitchMm = 1.0;
        std::string err;
        m_host->ApplyActiveInspectorPropJson(m_ownerPlayer,
            {{"target", "align"}, {"op", aOp}, {"pitch_mm", pitchMm}}, &err);
        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
    }

    LIXTEEN_WORKBENCH_HOST*        m_host            = nullptr;
    KIWAY_PLAYER*                  m_ownerPlayer     = nullptr;
    bool                           m_dark            = true;
    int                            m_selCount        = -1;
    bool                           m_selCountInit    = false;
    size_t                         m_lastStackupCount = 0;

    // Board overview widgets (selCount == 0)
    wxScrolledWindow*              m_idleScroll      = nullptr;
    SequoiaInspectorHeader*        m_idleHeader      = nullptr;
    MacCardPanel*                  m_sizeCard        = nullptr;
    wxStaticText*                  m_sizeSecLbl      = nullptr;
    BoardMetricTile*               m_tileSize        = nullptr;
    BoardMetricTile*               m_tileThick       = nullptr;
    BoardActiveLayerBar*           m_activeLayerBar  = nullptr;
    MacCardPanel*                  m_connCard        = nullptr;
    BoardRoutingProgressBar*       m_routingBar      = nullptr;
    BoardMetricTile*               m_tileFp          = nullptr;
    BoardMetricTile*               m_tileNets        = nullptr;
    BoardMetricTile*               m_tileUnrouted    = nullptr;
    BoardMetricTile*               m_tileVias        = nullptr;
    InspectorSectionHeader*        m_stackupHdr      = nullptr;
    MacCardPanel*                  m_stackupCard     = nullptr;
    BoardStackupList*              m_stackupList     = nullptr;
    RigidFlexInspectorSection*     m_flexSection     = nullptr;
    PcbPageInspectorSection*       m_pageSection     = nullptr;
    std::vector<BoardMetricTile*>  m_metricTiles;
    std::vector<MacToolbarButton*> m_ovBtns;

    // Multi-select batch card
    MacCardPanel*                  m_card            = nullptr;
    wxStaticText*                  m_hdrLbl          = nullptr;
    wxStaticText*                  m_breakdownLbl    = nullptr;
    RoundedInputBox                m_cmdInput;
    RoundedInputBox                m_pitchInput;
    std::vector<MacToolbarButton*> m_btns;
};

class FieldJustificationGrid : public wxPanel
{
public:
    FieldJustificationGrid(wxWindow*                       aParent,
                           bool                            aDark,
                           std::function<void(int, int)>   aOnPick)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_dark(aDark)
        , m_onPick(std::move(aOnPick))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(90, 90)));
        SetMaxSize(FromDIP(wxSize(96, 96)));
        SetCursor(wxCursor(wxCURSOR_HAND));
        Bind(wxEVT_PAINT, &FieldJustificationGrid::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_MOTION, [this](wxMouseEvent& aEvt) {
            const wxSize sz = GetClientSize();
            const int cw = std::max(1, sz.x / 3);
            const int ch = std::max(1, sz.y / 3);
            const int col = std::clamp(aEvt.GetX() / cw, 0, 2);
            const int row = std::clamp(aEvt.GetY() / ch, 0, 2);
            if (col != m_hoverCol || row != m_hoverRow)
            {
                m_hoverCol = col;
                m_hoverRow = row;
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
            const int cw = std::max(1, sz.x / 3);
            const int ch = std::max(1, sz.y / 3);
            const int col = std::clamp(aEvt.GetX() / cw, 0, 2);
            const int row = std::clamp(aEvt.GetY() / ch, 0, 2);
            m_hJust = col - 1;
            m_vJust = row - 1;
            Refresh(false);
            if (m_onPick) m_onPick(m_hJust, m_vJust);
        });
    }

    void SetJustify(int aH, int aV)
    {
        const int nh = std::clamp(aH, -1, 1);
        const int nv = std::clamp(aV, -1, 1);
        if (nh != m_hJust || nv != m_vJust)
        {
            m_hJust = nh;
            m_vJust = nv;
            Refresh(false);
        }
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        Refresh(false);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(m_dark);
        dc.SetBrush(wxBrush(pal.surfaceBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // Outer rounded shell
        gc->SetBrush(wxBrush(pal.inputBg));
        gc->SetPen(wxPen(pal.hairline, 1.0));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

        const double cellW = static_cast<double>(sz.x) / 3.0;
        const double cellH = static_cast<double>(sz.y) / 3.0;

        // Subtle grid dividers
        gc->SetPen(wxPen(pal.hairline, 1.0));
        gc->StrokeLine(cellW, FromDIP(4), cellW, sz.y - FromDIP(4));
        gc->StrokeLine(cellW * 2.0, FromDIP(4), cellW * 2.0, sz.y - FromDIP(4));
        gc->StrokeLine(FromDIP(4), cellH, sz.x - FromDIP(4), cellH);
        gc->StrokeLine(FromDIP(4), cellH * 2.0, sz.x - FromDIP(4), cellH * 2.0);

        static const char* kGlyphs[3][3] = {
            {"\xE2\x86\x96", "\xE2\x86\x91", "\xE2\x86\x97"},
            {"\xE2\x86\x90", "\xE2\x97\x8F", "\xE2\x86\x92"},
            {"\xE2\x86\x99", "\xE2\x86\x93", "\xE2\x86\x98"},
        };

        wxFont f = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_BOLD);

        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
            {
                const bool active  = (c - 1 == m_hJust && r - 1 == m_vJust);
                const bool hovered = (c == m_hoverCol && r == m_hoverRow);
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

                gc->SetFont(f, active ? wxColour(255, 255, 255) : pal.textPrimary);
                const wxString g = wxString::FromUTF8(kGlyphs[r][c]);
                double tw = 0.0, th = 0.0;
                gc->GetTextExtent(g, &tw, &th);
                gc->DrawText(g, c * cellW + (cellW - tw) * 0.5, r * cellH + (cellH - th) * 0.5);
            }
        }
    }

    bool                          m_dark     = true;
    int                           m_hJust    = -1;
    int                           m_vJust    = 0;
    int                           m_hoverCol = -1;
    int                           m_hoverRow = -1;
    std::function<void(int, int)> m_onPick;
};

class FieldInspectorPanelImpl final : public LIXTEEN_FIELD_INSPECTOR_PANEL
{
public:
    FieldInspectorPanelImpl(wxWindow*               aParent,
                                  LIXTEEN_WORKBENCH_HOST* aHost,
                                  KIWAY_PLAYER*           aOwnerPlayer)
        : LIXTEEN_FIELD_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header
        auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
        m_titleLbl   = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("参数值属性"));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
        hdrRow->Add(m_titleLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_badge = new MacStatusBadge(this, wxString::FromUTF8("Value"), MacBadgeTone::Accent, false);
        hdrRow->Add(m_badge, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        m_scroll->SetScrollRate(0, FromDIP(14));
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        // ---- Section 1: Location (X/Y + Rotation) ----
        auto* locCard = addSection(sSz, "位置 (Location)", true);
        auto* locSz   = new wxBoxSizer(wxVERTICAL);

        auto* xyRow = new wxBoxSizer(wxHORIZONTAL);
        m_unitLbl   = makeFormLabel(locCard, "(X/Y) mm", 56);
        xyRow->Add(m_unitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_xInput = MakeRoundedInput(locCard, m_dark, "X", [this]() { commitPos(); }, 54);
        m_yInput = MakeRoundedInput(locCard, m_dark, "Y", [this]() { commitPos(); }, 54);
        m_allInputs.push_back(m_xInput);
        m_allInputs.push_back(m_yInput);
        xyRow->Add(m_xInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        xyRow->Add(m_yInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        locSz->Add(xyRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* rotRow = new wxBoxSizer(wxHORIZONTAL);
        rotRow->Add(makeFormLabel(locCard, "旋转", 56), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_rotSeg = new MacSegmentedControl(locCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("0°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("90°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("180°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("270°"), wxEmptyString},
        });
        m_rotSeg->SetUseParentBg(true);
        m_rotSeg->SetSegmentMetricsDip(28, 24);
        m_rotSeg->SetFlexibleWidth(true, 88);
        m_rotSeg->SetOnChanged([this](int aIdx) {
            commitFieldPatch({{"rotation_deg", static_cast<double>(aIdx * 90)}});
        });
        rotRow->Add(m_rotSeg, 1, wxALIGN_CENTER_VERTICAL);
        locSz->Add(rotRow, 0, wxEXPAND);

        auto* locOut = new wxBoxSizer(wxVERTICAL);
        locOut->Add(locSz, 1, wxEXPAND | wxALL, FromDIP(8));
        locCard->SetSizer(locOut);

        // ---- Section 2: Properties (Component, Name, Value, Autoposition, Smart Parse + Quick Swap) ----
        auto* propCard = addSection(sSz, "属性 (Properties)", true);
        auto* propSz   = new wxBoxSizer(wxVERTICAL);

        auto* compRow = new wxBoxSizer(wxHORIZONTAL);
        compRow->Add(makeFormLabel(propCard, "所属器件", 56), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_parentBtn = new MacToolbarButton(propCard, wxID_ANY, wxString::FromUTF8("C1"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_parentBtn->SetMinHeightDip(22);
        m_parentBtn->SetToolTip(wxString::FromUTF8("点击选中所属器件并切换至完整器件属性"));
        m_parentBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitRawPatch({{"select_parent_symbol", true}});
        });
        m_innerBtns.push_back(m_parentBtn);
        compRow->Add(m_parentBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_swapBtn = new MacToolbarButton(propCard, wxID_ANY, wxString::FromUTF8("快速替换..."),
                                         MacIconId::PartsDb, MacButtonVariant::Capsule);
        m_swapBtn->SetMinHeightDip(22);
        m_swapBtn->SetToolTip(wxString::FromUTF8("按当前值、封装及耐压参数快速替换所属器件（不断线）"));
        m_swapBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitValueIfChanged();
            commitRawPatch({{"trigger_quick_swap", true}});
        });
        m_innerBtns.push_back(m_swapBtn);
        compRow->Add(m_swapBtn, 1, wxALIGN_CENTER_VERTICAL);
        propSz->Add(compRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* nameRow = new wxBoxSizer(wxHORIZONTAL);
        nameRow->Add(makeFormLabel(propCard, "字段名", 56), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_nameValLbl = new wxStaticText(propCard, wxID_ANY, wxString::FromUTF8("Value"));
        LixteenSetWindowFontRole(m_nameValLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        nameRow->Add(m_nameValLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_nameEye = new MiniVectorToggleIcon(propCard, MiniVectorToggleIcon::Kind::Eye, m_dark, false,
                                             "在原理图中显示 / 隐藏字段名",
                                             [this](bool aVis) { commitFieldPatch({{"show_name", aVis}}); });
        m_iconToggles.push_back(m_nameEye);
        nameRow->Add(m_nameEye, 0, wxALIGN_CENTER_VERTICAL);
        propSz->Add(nameRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* valRow = new wxBoxSizer(wxHORIZONTAL);
        valRow->Add(makeFormLabel(propCard, "数值", 56), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_valInput = MakeRoundedInput(propCard, m_dark, "如 22uF 25V / 10k 1%", [this]() {
            commitValueIfChanged();
        });
        if (m_valInput.ctrl)
        {
            m_valInput.ctrl->Bind(wxEVT_TEXT, [this](wxCommandEvent& aEvt) {
                updateParsedSpecBanner(TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue())));
                aEvt.Skip();
            });
            m_valInput.ctrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
                commitValueIfChanged();
                if (m_ownerPlayer)
                {
                    if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
                }
            });
            m_valInput.ctrl->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
                if (aEvt.GetKeyCode() == WXK_ESCAPE)
                {
                    SetRoundedInputTextProgrammatic(
                        m_valInput, wxString::FromUTF8(m_fieldState.value("text", std::string())));
                    updateParsedSpecBanner(m_fieldState.value("text", std::string()));
                    if (m_ownerPlayer)
                    {
                        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
                    }
                    return;
                }
                aEvt.Skip();
            });
        }
        m_allInputs.push_back(m_valInput);
        valRow->Add(m_valInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_valEye = new MiniVectorToggleIcon(propCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "在原理图中显示 / 隐藏数值",
                                            [this](bool aVis) { commitFieldPatch({{"visible", aVis}}); });
        m_iconToggles.push_back(m_valEye);
        valRow->Add(m_valEye, 0, wxALIGN_CENTER_VERTICAL);
        propSz->Add(valRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        // Live parsed electrical parameter pill (e.g. "解析参数: 22uF · 耐压 25V · 封装 0805")
        m_parsedHintLbl = new wxStaticText(propCard, wxID_ANY, wxEmptyString);
        LixteenSetWindowFontRole(m_parsedHintLbl, LIXTEEN_FONT_ROLE::CAPTION);
        m_parsedHintLbl->Hide();
        propSz->Add(m_parsedHintLbl, 0, wxEXPAND | wxLEFT | wxBOTTOM, FromDIP(4));

        // Autoposition toggle + 1-click Symmetric Ref/Value Align ("C1 || 4.7uF")
        auto* autoRow = new wxBoxSizer(wxHORIZONTAL);
        autoRow->Add(FromDIP(62), 0, 0);
        m_autoPosBtn = new MacToolbarButton(propCard, wxID_ANY, wxString::FromUTF8("自动定位"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_autoPosBtn->SetMinHeightDip(22);
        m_autoPosBtn->SetStatusDot(true, true);
        m_autoPosBtn->SetToolTip(wxString::FromUTF8("开启或关闭字段自动定位 (Autoposition)"));
        m_autoPosBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitFieldPatch({{"autoposition", !m_fieldState.value("autoposition", true)}});
        });
        m_innerBtns.push_back(m_autoPosBtn);
        autoRow->Add(m_autoPosBtn, 1, wxEXPAND | wxRIGHT, FromDIP(5));

        auto* tidySymBtn = new MacToolbarButton(propCard, wxID_ANY, wxString::FromUTF8("对称对齐位号/值"),
                                                MacIconId::AlignCenterH, MacButtonVariant::Capsule);
        tidySymBtn->SetMinHeightDip(22);
        tidySymBtn->SetToolTip(wxString::FromUTF8("一键将所属器件的位号与数值对称对齐至引脚上方同一水平基线 (如 C1 || 4.7uF · Alt+T)"));
        tidySymBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitValueIfChanged();
            commitRawPatch({{"trigger_auto_tidy_fields", true}});
        });
        m_innerBtns.push_back(tidySymBtn);
        autoRow->Add(tidySymBtn, 1, wxEXPAND);
        propSz->Add(autoRow, 0, wxEXPAND);

        auto* propOut = new wxBoxSizer(wxVERTICAL);
        propOut->Add(propSz, 1, wxEXPAND | wxALL, FromDIP(8));
        propCard->SetSizer(propOut);

        // ---- Section 3: Font, Preset Size, Color & 3x3 Justification (matches AD compact bar!) ----
        auto* fontCard = addSection(sSz, "字体、字号与对齐", true);
        auto* fontSz   = new wxBoxSizer(wxVERTICAL);

        auto* barRow = new wxBoxSizer(wxHORIZONTAL);
        m_fontPicker = new FontPickerButton(fontCard, m_dark, [this](const std::string& aFont) {
            commitFieldPatch({{"font", aFont}});
        }, 26);
        m_sizeCombo = new PresetFontSizeCombo(fontCard, m_dark, PresetFontSizeCombo::Mode::SchematicPt,
                                              [this](double aMm) {
                                                  commitFieldPatch({{"font_size_mm", aMm}});
                                              }, 26);
        m_sizeCombo->SetMinSize(FromDIP(wxSize(76, 26)));
        m_colorBtn = new InlineColorSwatchButton(
            fontCard, m_dark,
            [this](const std::string& aHex) { commitFieldPatch({{"color_hex", aHex}}); },
            [this]() { commitFieldPatch({{"reset_default_color", true}}); },
            26);
        barRow->Add(m_fontPicker, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        barRow->Add(m_sizeCombo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        barRow->Add(m_colorBtn, 0, wxALIGN_CENTER_VERTICAL);
        fontSz->Add(barRow, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        auto* szRow = new wxBoxSizer(wxHORIZONTAL);
        m_boldBtn = new MacToolbarButton(fontCard, wxID_ANY, wxString::FromUTF8("B"),
                                         MacIconId::None, MacButtonVariant::Capsule);
        m_boldBtn->SetMinSize(FromDIP(wxSize(28, 24)));
        m_boldBtn->SetMinHeightDip(24);
        m_boldBtn->SetToolTip(wxString::FromUTF8("粗体 (Bold)"));
        m_boldBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitFieldPatch({{"bold", !m_fieldState.value("bold", false)}});
        });
        m_innerBtns.push_back(m_boldBtn);
        szRow->Add(m_boldBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_italicBtn = new MacToolbarButton(fontCard, wxID_ANY, wxString::FromUTF8("I"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_italicBtn->SetMinSize(FromDIP(wxSize(28, 24)));
        m_italicBtn->SetMinHeightDip(24);
        m_italicBtn->SetToolTip(wxString::FromUTF8("斜体 (Italic)"));
        m_italicBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitFieldPatch({{"italic", !m_fieldState.value("italic", false)}});
        });
        m_innerBtns.push_back(m_italicBtn);
        szRow->Add(m_italicBtn, 0, wxALIGN_CENTER_VERTICAL);
        szRow->AddStretchSpacer(1);

        auto* szDownBtn = new MacToolbarButton(fontCard, wxID_ANY, wxString::FromUTF8("A-"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        szDownBtn->SetMinSize(FromDIP(wxSize(38, 24)));
        szDownBtn->SetMinHeightDip(24);
        szDownBtn->SetToolTip(wxString::FromUTF8("减小一档常用字号"));
        szDownBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_sizeCombo) m_sizeCombo->StepSize(-1);
        });
        m_innerBtns.push_back(szDownBtn);
        szRow->Add(szDownBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        auto* szUpBtn = new MacToolbarButton(fontCard, wxID_ANY, wxString::FromUTF8("A+"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        szUpBtn->SetMinSize(FromDIP(wxSize(38, 24)));
        szUpBtn->SetMinHeightDip(24);
        szUpBtn->SetToolTip(wxString::FromUTF8("增大一档常用字号"));
        szUpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_sizeCombo) m_sizeCombo->StepSize(+1);
        });
        m_innerBtns.push_back(szUpBtn);
        szRow->Add(szUpBtn, 0, wxALIGN_CENTER_VERTICAL);
        fontSz->Add(szRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* justRow = new wxBoxSizer(wxHORIZONTAL);
        m_fontUnitLbl = makeFormLabel(fontCard, "对齐 · 左下", 56);
        justRow->Add(m_fontUnitLbl, 0, wxALIGN_TOP | wxTOP | wxRIGHT, FromDIP(6));
        m_justGrid = new FieldJustificationGrid(fontCard, m_dark, [this](int aH, int aV) {
            commitFieldPatch({{"h_justify", aH}, {"v_justify", aV}});
        });
        justRow->Add(m_justGrid, 0, wxALIGN_TOP);
        fontSz->Add(justRow, 0, wxEXPAND);

        auto* fontOut = new wxBoxSizer(wxVERTICAL);
        fontOut->Add(fontSz, 1, wxEXPAND | wxALL, FromDIP(8));
        fontCard->SetSizer(fontOut);

        m_scroll->SetSizer(sSz);
        BindScrollWidthClamp(m_scroll);
        root->Add(m_scroll, 1, wxEXPAND | wxTOP, FromDIP(4));
        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.is_object() || !aState.value("is_single_field", false) ||
            !aState.contains("field") || !aState["field"].is_object())
        {
            return;
        }
        m_syncing    = true;
        m_imperial   = (aState.value("unit_system", std::string("mm")) == "mil");
        m_fieldState = aState["field"];

        const std::string fId    = m_fieldState.value("field_id", std::string("VALUE"));
        const std::string fName  = m_fieldState.value("field_name", std::string("Value"));
        const std::string text   = m_fieldState.value("text", std::string());
        const std::string pRef   = m_fieldState.value("parent_ref", std::string());
        const bool        isPwr  = m_fieldState.value("is_power_parent", false);
        bool              layoutChanged = false;

        if (m_titleLbl)
        {
            std::string title = (fId == "VALUE") ? "数值属性" : (fId == "REFERENCE" ? "位号属性" : "字段属性");
            if (!pRef.empty()) title += " · " + pRef;
            SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8(title));
        }
        if (m_badge)
        {
            m_badge->SetLabel(wxString::FromUTF8(fName.empty() ? fId : fName));
        }
        if (m_parentBtn)
        {
            m_parentBtn->SetLabel(wxString::FromUTF8(pRef.empty() ? "所属器件" : pRef));
            if (SetWindowShownIfChanged(m_parentBtn, !pRef.empty())) layoutChanged = true;
        }
        if (m_swapBtn)
        {
            if (SetWindowShownIfChanged(m_swapBtn, !pRef.empty() && !isPwr)) layoutChanged = true;
        }
        if (m_nameValLbl)
        {
            SetStaticTextIfChanged(m_nameValLbl, wxString::FromUTF8(fName.empty() ? fId : fName));
        }

        auto setTextSafe = [](RoundedInputBox& aBox, const std::string& aVal) {
            if (!aBox.ctrl || wxWindow::FindFocus() == aBox.ctrl) return;
            SetRoundedInputTextProgrammatic(aBox, wxString::FromUTF8(aVal));
        };

        const std::string unitTag = m_imperial ? "mil" : "mm";
        SetStaticTextIfChanged(m_unitLbl, wxString::FromUTF8("(X/Y) " + unitTag));

        setTextSafe(m_xInput, FormatCoordForUnit(m_fieldState.value("x_mm", 0.0), m_imperial));
        setTextSafe(m_yInput, FormatCoordForUnit(m_fieldState.value("y_mm", 0.0), m_imperial));
        setTextSafe(m_valInput, text);

        if (m_fontPicker) m_fontPicker->SetFontName(m_fieldState.value("font", std::string()));
        if (m_sizeCombo)  m_sizeCombo->SetSizeMm(m_fieldState.value("font_size_mm", 1.27), m_imperial);
        if (m_colorBtn)
        {
            m_colorBtn->SetColorState(
                m_fieldState.value("color_hex", std::string()),
                m_fieldState.value("effective_default_color_hex", std::string("#0F3D7A")));
        }
        SetStaticTextIfChanged(m_fontUnitLbl, wxString::FromUTF8(
            FormatAlignLabelZh(m_fieldState.value("h_justify", -1), m_fieldState.value("v_justify", 0))));

        if (m_rotSeg)
        {
            const int d = ((m_fieldState.value("rotation_deg", 0) % 360) + 360) % 360;
            int idx = 0;
            if (d >= 45 && d < 135) idx = 1;
            else if (d >= 135 && d < 225) idx = 2;
            else if (d >= 225 && d < 315) idx = 3;
            m_rotSeg->SetSelectedIndex(idx);
        }
        if (m_valEye) m_valEye->SetActive(m_fieldState.value("visible", true));
        if (m_nameEye) m_nameEye->SetActive(m_fieldState.value("show_name", false));
        if (m_autoPosBtn)
        {
            const bool ap = m_fieldState.value("autoposition", true);
            m_autoPosBtn->SetStatusDot(true, ap);
            m_autoPosBtn->SetActive(ap);
        }
        if (m_boldBtn) m_boldBtn->SetActive(m_fieldState.value("bold", false));
        if (m_italicBtn) m_italicBtn->SetActive(m_fieldState.value("italic", false));
        if (m_justGrid)
        {
            m_justGrid->SetJustify(m_fieldState.value("h_justify", -1), m_fieldState.value("v_justify", 0));
        }

        if (updateParsedSpecBanner(text)) layoutChanged = true;

        m_syncing = false;
        if (layoutChanged)
        {
            RefreshSequoiaVerticalScroll(m_scroll);
        }
    }

    bool FocusValueInput() override
    {
        if (!m_valInput.ctrl) return false;
        if (m_scroll) m_scroll->Scroll(0, 0);
        m_valInput.ctrl->SetFocus();
        m_valInput.ctrl->SelectAll();
        wxWeakRef<wxTextCtrl> ctrlRef(m_valInput.ctrl);
        CallAfter([ctrlRef]() {
            if (auto* tc = ctrlRef.get(); tc && !tc->IsBeingDeleted())
            {
                if (wxWindow::FindFocus() != tc)
                {
                    tc->SetFocus();
                }
                tc->SelectAll();
            }
        });
        return true;
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        SetBackgroundColour(c.chromeBg);
        if (m_titleLbl)
        {
            m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5));
            m_titleLbl->SetBackgroundColour(c.chromeBg);
            m_titleLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_badge)
        {
            m_badge->SetBackgroundColour(c.chromeBg);
            m_badge->ApplyTheme(aDark);
        }
        if (m_scroll) m_scroll->SetBackgroundColour(c.chromeBg);
        for (auto* sec : m_secHeaders) if (sec) sec->ApplyTheme(aDark);
        for (auto* card : m_sectionCards) if (card) card->SetCardColours(c.cardBg, c.cardBorder);
        for (auto* lbl : m_formLabels)
        {
            if (lbl) RefreshSequoiaFormLabelFont(lbl, c.cardBg, c.textSecondary, 52);
        }
        if (m_nameValLbl)
        {
            m_nameValLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            m_nameValLbl->SetBackgroundColour(c.cardBg);
            m_nameValLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_parsedHintLbl)
        {
            m_parsedHintLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            m_parsedHintLbl->SetBackgroundColour(c.cardBg);
            m_parsedHintLbl->SetForegroundColour(c.softBlueFg);
        }
        for (auto& inp : m_allInputs) ApplyRoundedInputTheme(inp, aDark);
        for (auto* ico : m_iconToggles) if (ico) ico->ApplyTheme(aDark);
        for (auto* btn : m_innerBtns)
        {
            if (btn)
            {
                btn->SetBackgroundColour(c.cardBg);
                btn->ApplyTheme(aDark);
            }
        }
        if (m_rotSeg)
        {
            m_rotSeg->SetBackgroundColour(c.cardBg);
            m_rotSeg->ApplyTheme(aDark);
        }
        if (m_fontPicker) m_fontPicker->ApplyTheme(aDark);
        if (m_sizeCombo)  m_sizeCombo->ApplyTheme(aDark);
        if (m_colorBtn)   m_colorBtn->ApplyTheme(aDark);
        if (m_justGrid)   m_justGrid->ApplyTheme(aDark);
        SyncScrollWidthClamp(m_scroll);
        Refresh(false);
    }

private:
    MacCardPanel* addSection(wxBoxSizer* aTargetSz, const std::string& aTitle, bool aDefaultExpanded = true)
    {
        auto* card = new MacCardPanel(m_scroll, 10);
        auto* hdr  = new InspectorSectionHeader(
            m_scroll, aTitle, m_dark, aDefaultExpanded,
            [this, card](bool aExp) {
                ToggleInspectorSectionSmooth(m_scroll, this, card, aExp);
            });
        aTargetSz->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
        aTargetSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(3));
        card->Show(aDefaultExpanded);
        m_secHeaders.push_back(hdr);
        m_sectionCards.push_back(card);
        return card;
    }

    wxStaticText* makeFormLabel(wxWindow* aParent, const std::string& aText, int aWidthDip = 56)
    {
        auto* st = new wxStaticText(aParent, wxID_ANY, wxString::FromUTF8(aText),
                                    wxDefaultPosition, FromDIP(wxSize(aWidthDip, -1)),
                                    wxALIGN_RIGHT | wxST_NO_AUTORESIZE);
        LixteenSetWindowFontRole(st, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        m_formLabels.push_back(st);
        return st;
    }

    bool updateParsedSpecBanner(const std::string& aValText)
    {
        if (!m_parsedHintLbl) return false;
        const std::string fId = m_fieldState.value("field_id", std::string("VALUE"));
        if (fId != "VALUE" || m_fieldState.value("is_power_parent", false))
        {
            return SetWindowShownIfChanged(m_parsedHintLbl, false);
        }
        const auto parsed = lixteen::library::ParseComponentValueAndSpecs(
            m_fieldState.value("parent_ref", std::string()),
            aValText,
            m_fieldState.value("parent_footprint", std::string()),
            "");
        if (parsed.has_compound_params || parsed.voltage_v > 0.0 || !parsed.dielectric.empty() ||
            parsed.tolerance_pct > 0.0 || parsed.current_a > 0.0)
        {
            std::string hint = "智能解析: " + parsed.primary_value;
            if (parsed.voltage_v > 0.0)
            {
                char vb[24]{};
                std::snprintf(vb, sizeof(vb), " · 耐压 %.4gV", parsed.voltage_v);
                hint += vb;
            }
            if (!parsed.dielectric.empty()) hint += " · " + parsed.dielectric;
            if (parsed.tolerance_pct > 0.0)
            {
                char tb[24]{};
                std::snprintf(tb, sizeof(tb), " · ±%.3g%%", parsed.tolerance_pct);
                hint += tb;
            }
            if (parsed.current_a > 0.0)
            {
                char ab[24]{};
                std::snprintf(ab, sizeof(ab), " · %.3gA", parsed.current_a);
                hint += ab;
            }
            if (!parsed.package_code.empty()) hint += " · " + parsed.package_code;
            const int maxW = std::max(FromDIP(140), (m_scroll ? m_scroll->GetClientSize().x : GetClientSize().x) - FromDIP(38));
            const wxString wrapped = WrapTextCjkPx(m_parsedHintLbl, m_parsedHintLbl->GetFont(),
                                                   wxString::FromUTF8(hint), maxW);
            m_parsedHintLbl->SetMinSize(wxSize(0, -1));
            const bool txtCh = SetStaticTextIfChanged(m_parsedHintLbl, wrapped);
            const bool visCh = SetWindowShownIfChanged(m_parsedHintLbl, true);
            return txtCh || visCh;
        }
        else
        {
            return SetWindowShownIfChanged(m_parsedHintLbl, false);
        }
    }

    void commitRawPatch(const nlohmann::json& aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        std::string err;
        m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err);
    }

    void commitFieldPatch(nlohmann::json aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["target"] = "field";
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

    void commitValueIfChanged()
    {
        if (m_syncing || !m_valInput.ctrl) return;
        const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
        if (v != m_fieldState.value("text", std::string()))
        {
            commitFieldPatch({{"text", v}});
        }
    }

    void commitPos()
    {
        if (m_syncing || !m_xInput.ctrl || !m_yInput.ctrl) return;
        double xv = 0.0, yv = 0.0;
        if (!ParseDoubleFlexible(SafeUtf8(m_xInput.ctrl->GetValue()), xv)) return;
        if (!ParseDoubleFlexible(SafeUtf8(m_yInput.ctrl->GetValue()), yv)) return;
        const double xMm = m_imperial ? (xv * 0.0254) : xv;
        const double yMm = m_imperial ? (yv * 0.0254) : yv;
        if (std::abs(xMm - m_fieldState.value("x_mm", 0.0)) > 1e-4 ||
            std::abs(yMm - m_fieldState.value("y_mm", 0.0)) > 1e-4)
        {
            commitFieldPatch({{"x_mm", xMm}, {"y_mm", yMm}});
        }
    }

    LIXTEEN_WORKBENCH_HOST*              m_host          = nullptr;
    KIWAY_PLAYER*                        m_ownerPlayer   = nullptr;
    bool                                 m_dark          = true;
    bool                                 m_imperial      = false;
    bool                                 m_syncing       = false;
    nlohmann::json                       m_fieldState;

    wxStaticText*                        m_titleLbl      = nullptr;
    MacStatusBadge*                      m_badge         = nullptr;
    wxScrolledWindow*                    m_scroll        = nullptr;
    wxStaticText*                        m_unitLbl       = nullptr;
    wxStaticText*                        m_fontUnitLbl   = nullptr;
    wxStaticText*                        m_nameValLbl    = nullptr;
    wxStaticText*                        m_parsedHintLbl = nullptr;
    RoundedInputBox                      m_xInput;
    RoundedInputBox                      m_yInput;
    RoundedInputBox                      m_valInput;
    FontPickerButton*                    m_fontPicker    = nullptr;
    PresetFontSizeCombo*                 m_sizeCombo     = nullptr;
    InlineColorSwatchButton*             m_colorBtn      = nullptr;
    MacSegmentedControl*                 m_rotSeg        = nullptr;
    MacToolbarButton*                    m_parentBtn     = nullptr;
    MacToolbarButton*                    m_swapBtn       = nullptr;
    MacToolbarButton*                    m_autoPosBtn    = nullptr;
    MacToolbarButton*                    m_boldBtn       = nullptr;
    MacToolbarButton*                    m_italicBtn     = nullptr;
    MiniVectorToggleIcon*                m_nameEye       = nullptr;
    MiniVectorToggleIcon*                m_valEye        = nullptr;
    FieldJustificationGrid*              m_justGrid      = nullptr;

    std::vector<InspectorSectionHeader*> m_secHeaders;
    std::vector<MacCardPanel*>           m_sectionCards;
    std::vector<wxStaticText*>           m_formLabels;
    std::vector<RoundedInputBox>         m_allInputs;
    std::vector<MiniVectorToggleIcon*>   m_iconToggles;
    std::vector<MacToolbarButton*>       m_innerBtns;
};

class SchPageInspectorPanelImpl final : public LIXTEEN_SCH_PAGE_INSPECTOR_PANEL
{
public:
    SchPageInspectorPanelImpl(wxWindow*               aParent,
                                     LIXTEEN_WORKBENCH_HOST* aHost,
                                     KIWAY_PLAYER*           aOwnerPlayer)
        : LIXTEEN_SCH_PAGE_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
        m_titleLbl   = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("原理图图纸"));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
        hdrRow->Add(m_titleLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_badge = new MacStatusBadge(this, wxString::FromUTF8("A4 横"), MacBadgeTone::Accent, false);
        hdrRow->Add(m_badge, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        m_scroll->SetScrollRate(0, FromDIP(14));
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        // ---- Section 1: Quick Page Size & Auto-Fit ----
        auto* sizeCard = addSection(sSz, "图幅尺寸 (Page Size)", true);
        auto* sizeSz   = new wxBoxSizer(wxVERTICAL);

        m_isoSeg = new MacSegmentedControl(sizeCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("A4"), wxString::FromUTF8("297 × 210 mm")},
            {MacIconId::None, wxString::FromUTF8("A3"), wxString::FromUTF8("420 × 297 mm")},
            {MacIconId::None, wxString::FromUTF8("A2"), wxString::FromUTF8("594 × 420 mm")},
            {MacIconId::None, wxString::FromUTF8("A1"), wxString::FromUTF8("841 × 594 mm")},
            {MacIconId::None, wxString::FromUTF8("A0"), wxString::FromUTF8("1189 × 841 mm")},
        });
        m_isoSeg->SetUseParentBg(true);
        m_isoSeg->SetSegmentMetricsDip(28, 24);
        m_isoSeg->SetFlexibleWidth(true, 96);
        m_isoSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing) return;
            static constexpr const char* kCodes[] = {"A4", "A3", "A2", "A1", "A0"};
            if (aIdx >= 0 && aIdx < 5)
            {
                commitPagePatch({{"size_code", kCodes[aIdx]}, {"portrait", m_portrait}});
            }
        });
        sizeSz->Add(m_isoSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* oriRow = new wxBoxSizer(wxHORIZONTAL);
        oriRow->Add(makeFormLabel(sizeCard, "方向", 44), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_oriSeg = new MacSegmentedControl(sizeCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("横向"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("纵向"), wxEmptyString},
        });
        m_oriSeg->SetUseParentBg(true);
        m_oriSeg->SetSegmentMetricsDip(36, 24);
        m_oriSeg->SetFlexibleWidth(true, 80);
        m_oriSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing) return;
            const bool wantPortrait = (aIdx == 1);
            if (wantPortrait != m_portrait)
            {
                commitPagePatch({{"portrait", wantPortrait}});
            }
        });
        oriRow->Add(m_oriSeg, 1, wxALIGN_CENTER_VERTICAL);
        sizeSz->Add(oriRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* customRow = new wxBoxSizer(wxHORIZONTAL);
        customRow->Add(makeFormLabel(sizeCard, "自定义", 46), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_wInput = MakeRoundedInput(sizeCard, m_dark, "宽 mm", [this]() { commitCustomSize(); }, 50);
        m_hInput = MakeRoundedInput(sizeCard, m_dark, "高 mm", [this]() { commitCustomSize(); }, 50);
        m_allInputs.push_back(m_wInput);
        m_allInputs.push_back(m_hInput);
        customRow->Add(m_wInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        customRow->Add(m_hInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_applyCustomBtn = new MacToolbarButton(sizeCard, wxID_ANY, wxString::FromUTF8("应用"),
                                                MacIconId::None, MacButtonVariant::Capsule);
        m_applyCustomBtn->SetMinHeightDip(24);
        m_applyCustomBtn->SetToolTip(wxString::FromUTF8("应用输入的自定义宽度与高度 (mm)"));
        m_applyCustomBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { commitCustomSize(); });
        m_innerBtns.push_back(m_applyCustomBtn);
        customRow->Add(m_applyCustomBtn, 0, wxALIGN_CENTER_VERTICAL);
        sizeSz->Add(customRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_autoFitIsoBtn = new MacToolbarButton(sizeCard, wxID_ANY, wxString::FromUTF8("按器件自动适配图幅 (ISO)"),
                                               MacIconId::Refresh, MacButtonVariant::Capsule);
        m_autoFitIsoBtn->SetMinHeightDip(26);
        m_autoFitIsoBtn->SetToolTip(wxString::FromUTF8("自动测算当前摆放器件范围，匹配最小合适标准图幅 (A4~A0) 并居中对齐格点"));
        m_autoFitIsoBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPagePatch({{"auto_fit", "standard"}, {"center_contents", true}});
        });
        m_innerBtns.push_back(m_autoFitIsoBtn);
        sizeSz->Add(m_autoFitIsoBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        m_autoFitCustomBtn = new MacToolbarButton(sizeCard, wxID_ANY, wxString::FromUTF8("紧贴器件自定义图幅"),
                                                  MacIconId::DocumentSheet, MacButtonVariant::Capsule);
        m_autoFitCustomBtn->SetMinHeightDip(24);
        m_autoFitCustomBtn->SetToolTip(wxString::FromUTF8("按已摆放器件紧密计算自定义图幅并居中"));
        m_autoFitCustomBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPagePatch({{"auto_fit", "custom"}, {"center_contents", true}});
        });
        m_innerBtns.push_back(m_autoFitCustomBtn);
        sizeSz->Add(m_autoFitCustomBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        m_contentSizeLbl = new wxStaticText(sizeCard, wxID_ANY, wxString::FromUTF8("当前摆放范围: 0 × 0 mm"));
        m_contentSizeLbl->SetMinSize(wxSize(0, -1));
        LixteenSetWindowFontRole(m_contentSizeLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        m_secondaryLabels.push_back(m_contentSizeLbl);
        sizeSz->Add(m_contentSizeLbl, 0, wxEXPAND | wxTOP, FromDIP(4));

        auto* sizeOut = new wxBoxSizer(wxVERTICAL);
        sizeOut->Add(sizeSz, 1, wxEXPAND | wxALL, FromDIP(8));
        sizeCard->SetSizer(sizeOut);

        // ---- Section 2: Page Boundary Protection ----
        auto* protCard = addSection(sSz, "原理图页保护 (Boundary)", true);
        auto* protSz   = new wxBoxSizer(wxVERTICAL);

        m_protectBtn = new MacToolbarButton(protCard, wxID_ANY, wxString::FromUTF8("禁止器件与连线超出图幅边界"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_protectBtn->SetMinHeightDip(26);
        m_protectBtn->SetStatusDot(true, true);
        m_protectBtn->SetActive(true);
        m_protectBtn->SetToolTip(wxString::FromUTF8("开启后移动、放置器件或绘线均严格限制在原理图页框内，并拦截小于电路尺寸的误缩页"));
        m_protectBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const bool next = !m_pageProtect;
            if (m_host) m_host->SetSchematicPageProtection(next);
            commitPagePatch({{"page_protect", next}});
        });
        m_innerBtns.push_back(m_protectBtn);
        protSz->Add(m_protectBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        m_outsideLbl = new wxStaticText(protCard, wxID_ANY, wxString::FromUTF8("✓ 全部对象位于原理图页内"));
        m_outsideLbl->SetMinSize(wxSize(0, -1));
        LixteenSetWindowFontRole(m_outsideLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_SEMIBOLD);
        protSz->Add(m_outsideLbl, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));

        m_recenterBtn = new MacToolbarButton(protCard, wxID_ANY, wxString::FromUTF8("超界对象一键归位 / 自动扩页"),
                                             MacIconId::AlignLeft, MacButtonVariant::Capsule);
        m_recenterBtn->SetMinHeightDip(24);
        m_recenterBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPagePatch({{"auto_fit", "recenter_inside"}});
        });
        m_innerBtns.push_back(m_recenterBtn);
        m_recenterBtn->Hide();
        protSz->Add(m_recenterBtn, 0, wxEXPAND);

        m_statusMsgLbl = new wxStaticText(protCard, wxID_ANY, wxEmptyString);
        m_statusMsgLbl->SetMinSize(wxSize(0, -1));
        LixteenSetWindowFontRole(m_statusMsgLbl, LIXTEEN_FONT_ROLE::CAPTION);
        m_statusMsgLbl->Hide();
        protSz->Add(m_statusMsgLbl, 0, wxEXPAND | wxTOP, FromDIP(4));

        auto* protOut = new wxBoxSizer(wxVERTICAL);
        protOut->Add(protSz, 1, wxEXPAND | wxALL, FromDIP(8));
        protCard->SetSizer(protOut);

        // ---- Section 3: Title Block (Auto-Generated + Custom Override) ----
        auto* tbCard = addSection(sSz, "标题栏信息 (Title Block)", true);
        auto* tbSz   = new wxBoxSizer(wxVERTICAL);

        m_tbMetaLbl = new wxStaticText(tbCard, wxID_ANY, wxString::FromUTF8("第 1 / 1 页 · 112 × 18 mm（右下角自动适配）"));
        m_tbMetaLbl->SetMinSize(wxSize(0, -1));
        LixteenSetWindowFontRole(m_tbMetaLbl, LIXTEEN_FONT_ROLE::CAPTION);
        m_secondaryLabels.push_back(m_tbMetaLbl);
        tbSz->Add(m_tbMetaLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        m_tbStyleSeg = new MacSegmentedControl(tbCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("精简3行"), wxString::FromUTF8("工程精简 3 行标题栏（默认推荐）")},
            {MacIconId::None, wxString::FromUTF8("经典3行"), wxString::FromUTF8("经典双区 3 行标题栏")},
            {MacIconId::None, wxString::FromUTF8("超薄2行"), wxString::FromUTF8("超薄紧凑 2 行（最省画布）")},
        });
        m_tbStyleSeg->SetUseParentBg(true);
        m_tbStyleSeg->SetSegmentMetricsDip(32, 22);
        m_tbStyleSeg->SetFlexibleWidth(true, 96);
        m_tbStyleSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing) return;
            static constexpr const char* kStyles[] = {"slim3", "classic3", "ultra2"};
            if (aIdx >= 0 && aIdx < 3)
                commitPagePatch({{"tb_style", kStyles[aIdx]}});
        });
        tbSz->Add(m_tbStyleSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        auto* langZoneRow = new wxBoxSizer(wxHORIZONTAL);
        m_tbLangSeg = new MacSegmentedControl(tbCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("中文"), wxString::FromUTF8("中文标题栏小标签")},
            {MacIconId::None, wxString::FromUTF8("EN"),   wxString::FromUTF8("英文标题栏小标签")},
        });
        m_tbLangSeg->SetUseParentBg(true);
        m_tbLangSeg->SetSegmentMetricsDip(28, 22);
        m_tbLangSeg->SetFlexibleWidth(true, 64);
        m_tbLangSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing) return;
            commitPagePatch({{"tb_lang", aIdx == 1 ? "en" : "zh"}});
        });
        langZoneRow->Add(m_tbLangSeg, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        m_tbZonesBtn = new MacToolbarButton(tbCard, wxID_ANY, wxString::FromUTF8("坐标带"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_tbZonesBtn->SetMinHeightDip(22);
        m_tbZonesBtn->SetStatusDot(true, false);
        m_tbZonesBtn->SetToolTip(wxString::FromUTF8("显示或隐藏四边参考坐标分区带 (1..N / A..Z)"));
        m_tbZonesBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPagePatch({{"tb_zones", !m_tbZones}});
        });
        m_innerBtns.push_back(m_tbZonesBtn);
        langZoneRow->Add(m_tbZonesBtn, 0, wxALIGN_CENTER_VERTICAL);
        tbSz->Add(langZoneRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto addTbRow = [&](const char* aLbl, RoundedInputBox& aOut, const char* aKey, const char* aHint) {
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            row->Add(makeFormLabel(tbCard, aLbl, 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            aOut = MakeRoundedInput(tbCard, m_dark, aHint, [this, aKey, &aOut]() {
                if (m_syncing || !aOut.ctrl) return;
                commitPagePatch({{aKey, SafeUtf8(aOut.ctrl->GetValue())}});
            });
            m_allInputs.push_back(aOut);
            row->Add(aOut.shell, 1, wxALIGN_CENTER_VERTICAL);
            tbSz->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        };

        addTbRow("图纸名称", m_titleInput, "title", "留空自动取当前图纸页名");
        addTbRow("项目名称", m_projectInput, "project_name", "留空自动取当前工程名");
        addTbRow("公司", m_companyInput, "company", "公司/单位（自动记住）");

        auto* revAuthRow = new wxBoxSizer(wxHORIZONTAL);
        revAuthRow->Add(makeFormLabel(tbCard, "版本", 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_revInput = MakeRoundedInput(tbCard, m_dark, "V1.0", [this]() {
            if (m_syncing || !m_revInput.ctrl) return;
            commitPagePatch({{"rev", SafeUtf8(m_revInput.ctrl->GetValue())}});
        }, 44);
        m_allInputs.push_back(m_revInput);
        revAuthRow->Add(m_revInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        revAuthRow->Add(makeFormLabel(tbCard, "作者", 28), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_authorInput = MakeRoundedInput(tbCard, m_dark, "自动", [this]() {
            if (m_syncing || !m_authorInput.ctrl) return;
            commitPagePatch({{"author", SafeUtf8(m_authorInput.ctrl->GetValue())}});
        }, 48);
        m_allInputs.push_back(m_authorInput);
        revAuthRow->Add(m_authorInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        tbSz->Add(revAuthRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        auto* chkNoteRow = new wxBoxSizer(wxHORIZONTAL);
        chkNoteRow->Add(makeFormLabel(tbCard, "审核", 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_reviewerInput = MakeRoundedInput(tbCard, m_dark, "选填", [this]() {
            if (m_syncing || !m_reviewerInput.ctrl) return;
            commitPagePatch({{"reviewer", SafeUtf8(m_reviewerInput.ctrl->GetValue())}});
        }, 44);
        m_allInputs.push_back(m_reviewerInput);
        chkNoteRow->Add(m_reviewerInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        chkNoteRow->Add(makeFormLabel(tbCard, "备注", 28), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_notesInput = MakeRoundedInput(tbCard, m_dark, "选填", [this]() {
            if (m_syncing || !m_notesInput.ctrl) return;
            commitPagePatch({{"notes", SafeUtf8(m_notesInput.ctrl->GetValue())}});
        }, 48);
        m_allInputs.push_back(m_notesInput);
        chkNoteRow->Add(m_notesInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        tbSz->Add(chkNoteRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        auto* dateRow = new wxBoxSizer(wxHORIZONTAL);
        dateRow->Add(makeFormLabel(tbCard, "日期", 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_dateInput = MakeRoundedInput(tbCard, m_dark, "自动日期", [this]() {
            if (m_syncing || !m_dateInput.ctrl) return;
            const std::string val = TrimAsciiCopy(SafeUtf8(m_dateInput.ctrl->GetValue()));
            if (val.empty())
                commitPagePatch({{"date_mode", "auto_date"}, {"date", ""}});
            else
                commitPagePatch({{"date_mode", "fixed"}, {"date", val}});
        }, 60);
        m_allInputs.push_back(m_dateInput);
        dateRow->Add(m_dateInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_nowDateBtn = new MacToolbarButton(tbCard, wxID_ANY, wxString::FromUTF8("此刻"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_nowDateBtn->SetMinHeightDip(22);
        m_nowDateBtn->SetToolTip(wxString::FromUTF8("填入当前本地日期与时间并锁定"));
        m_nowDateBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const wxString stamp = wxDateTime::Now().Format(wxS("%Y-%m-%d %H:%M"));
            commitPagePatch({{"date_mode", "fixed"}, {"date", SafeUtf8(stamp)}});
        });
        m_innerBtns.push_back(m_nowDateBtn);
        dateRow->Add(m_nowDateBtn, 0, wxALIGN_CENTER_VERTICAL);
        tbSz->Add(dateRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        auto* dmRow = new wxBoxSizer(wxHORIZONTAL);
        dmRow->Add(makeFormLabel(tbCard, "时间", 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_tbDateModeSeg = new MacSegmentedControl(tbCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("自动日"), wxString::FromUTF8("自动跟随当前日期")},
            {MacIconId::None, wxString::FromUTF8("日期+时"), wxString::FromUTF8("自动跟随日期与时间")},
            {MacIconId::None, wxString::FromUTF8("固定"),   wxString::FromUTF8("手动固定日期文本")},
        });
        m_tbDateModeSeg->SetUseParentBg(true);
        m_tbDateModeSeg->SetSegmentMetricsDip(28, 22);
        m_tbDateModeSeg->SetFlexibleWidth(true, 88);
        m_tbDateModeSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing) return;
            if (aIdx == 0)
                commitPagePatch({{"date_mode", "auto_date"}});
            else if (aIdx == 1)
                commitPagePatch({{"date_mode", "auto_dt"}});
            else
            {
                const std::string cur = m_dateInput.ctrl ? SafeUtf8(m_dateInput.ctrl->GetValue()) : "";
                commitPagePatch({{"date_mode", "fixed"},
                                 {"date", cur.empty() ? SafeUtf8(wxDateTime::Now().Format(wxS("%Y-%m-%d %H:%M"))) : cur}});
            }
        });
        dmRow->Add(m_tbDateModeSeg, 1, wxALIGN_CENTER_VERTICAL);
        tbSz->Add(dmRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* actRow1 = new wxBoxSizer(wxHORIZONTAL);
        m_syncAllBtn = new MacToolbarButton(tbCard, wxID_ANY, wxString::FromUTF8("同步全工程页"),
                                            MacIconId::Refresh, MacButtonVariant::Capsule);
        m_syncAllBtn->SetMinHeightDip(24);
        m_syncAllBtn->SetToolTip(wxString::FromUTF8("将项目名称、公司、版本、作者、审核与备注一键同步到全工程所有原理图页"));
        m_syncAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPagePatch({{"sync_shared_all_sheets", true}});
        });
        m_innerBtns.push_back(m_syncAllBtn);
        actRow1->Add(m_syncAllBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_resetAutoBtn = new MacToolbarButton(tbCard, wxID_ANY, wxString::FromUTF8("恢复自动"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        m_resetAutoBtn->SetMinHeightDip(24);
        m_resetAutoBtn->SetToolTip(wxString::FromUTF8("清空当前页手动覆盖，自动生成图纸名称、项目名称、版本、作者与日期"));
        m_resetAutoBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPagePatch({{"reset_auto_fields", true}});
        });
        m_innerBtns.push_back(m_resetAutoBtn);
        actRow1->Add(m_resetAutoBtn, 0, wxALIGN_CENTER_VERTICAL);
        tbSz->Add(actRow1, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        auto* actRow2 = new wxBoxSizer(wxHORIZONTAL);
        m_fullSetupBtn = new MacToolbarButton(tbCard, wxID_ANY, wxString::FromUTF8("完整页面与图框设置..."),
                                              MacIconId::None, MacButtonVariant::Capsule);
        m_fullSetupBtn->SetMinHeightDip(24);
        m_fullSetupBtn->SetToolTip(wxString::FromUTF8("立即打开页面与图框标题栏设置窗口（支持矢量预览与自定义 .kicad_wks）"));
        m_fullSetupBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPagePatch({{"open_page_setup_dialog", true}});
        });
        m_innerBtns.push_back(m_fullSetupBtn);
        actRow2->Add(m_fullSetupBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_focusCornerBtn = new MacToolbarButton(tbCard, wxID_ANY, wxString::FromUTF8("看右下角"),
                                                MacIconId::None, MacButtonVariant::Capsule);
        m_focusCornerBtn->SetMinHeightDip(24);
        m_focusCornerBtn->SetToolTip(wxString::FromUTF8("将画布定位并放大到右下角标题栏方便核对"));
        m_focusCornerBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPagePatch({{"focus_title_block", true}});
        });
        m_innerBtns.push_back(m_focusCornerBtn);
        actRow2->Add(m_focusCornerBtn, 0, wxALIGN_CENTER_VERTICAL);
        tbSz->Add(actRow2, 0, wxEXPAND | wxTOP, FromDIP(1));

        auto* tbOut = new wxBoxSizer(wxVERTICAL);
        tbOut->Add(tbSz, 1, wxEXPAND | wxALL, FromDIP(8));
        tbCard->SetSizer(tbOut);

        m_scroll->SetSizer(sSz);
        BindScrollWidthClamp(m_scroll);
        root->Add(m_scroll, 1, wxEXPAND | wxTOP, FromDIP(4));
        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.is_object() || !aState.contains("page") || !aState["page"].is_object())
            return;

        const auto& pg = aState["page"];
        const int   wrapAvailW = std::max(
            FromDIP(140),
            (m_scroll ? m_scroll->GetClientSize().x : GetClientSize().x) - FromDIP(38));
        if (m_hasLastPage && pg == m_lastPageJson && !m_statusLayoutDirty &&
            std::abs(wrapAvailW - m_lastWrapW) < FromDIP(8))
        {
            return;
        }
        m_lastPageJson      = pg;
        m_hasLastPage       = true;
        m_lastWrapW         = wrapAvailW;
        bool layoutChanged  = m_statusLayoutDirty;
        m_statusLayoutDirty = false;

        m_syncing = true;
        const std::string pType = pg.value("type", std::string("A4"));
        const bool isCustom     = pg.value("is_custom", false);
        m_portrait              = pg.value("portrait", false);
        m_pageProtect           = pg.value("page_protect", true);
        const double wMm        = pg.value("width_mm", 297.0);
        const double hMm        = pg.value("height_mm", 210.0);
        const double cwMm       = pg.value("content_w_mm", 0.0);
        const double chMm       = pg.value("content_h_mm", 0.0);
        const int    outsideCnt = pg.value("outside_count", 0);

        if (m_badge)
        {
            char buf[64]{};
            if (isCustom)
                std::snprintf(buf, sizeof(buf), "%.0f×%.0fmm", wMm, hMm);
            else
                std::snprintf(buf, sizeof(buf), "%s %s", pType.c_str(), m_portrait ? "竖" : "横");
            m_badge->SetBadge(wxString::FromUTF8(buf), MacBadgeTone::Accent, false);
        }

        if (m_isoSeg)
        {
            int idx = -1;
            if (!isCustom)
            {
                if (pType == "A4") idx = 0;
                else if (pType == "A3") idx = 1;
                else if (pType == "A2") idx = 2;
                else if (pType == "A1") idx = 3;
                else if (pType == "A0") idx = 4;
            }
            if (idx >= 0) m_isoSeg->SetSelectedIndex(idx);
            else m_isoSeg->ClearSelection();
        }
        if (m_oriSeg) m_oriSeg->SetSelectedIndex(m_portrait ? 1 : 0);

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

        char wBuf[32]{}, hBuf[32]{}, cBuf[128]{};
        std::snprintf(wBuf, sizeof(wBuf), "%.1f", wMm);
        std::snprintf(hBuf, sizeof(hBuf), "%.1f", hMm);
        std::snprintf(cBuf, sizeof(cBuf), "器件范围: %.0f × %.0f mm\n当前图幅: %.0f × %.0f mm",
                      cwMm, chMm, wMm, hMm);
        setTextSafe(m_wInput, wBuf);
        setTextSafe(m_hInput, hBuf);
        if (m_contentSizeLbl)
        {
            const wxString wrapped = WrapTextCjkPx(
                m_contentSizeLbl, m_contentSizeLbl->GetFont(), wxString::FromUTF8(cBuf), wrapAvailW);
            const int prevLines = m_contentSizeLbl->GetLabel().Freq(wxS('\n'));
            if (SetStaticTextIfChanged(m_contentSizeLbl, wrapped) && wrapped.Freq(wxS('\n')) != prevLines)
                layoutChanged = true;
        }

        if (m_protectBtn)
        {
            m_protectBtn->SetStatusDot(true, m_pageProtect);
            m_protectBtn->SetActive(m_pageProtect);
        }

        const MacThemePalette pal = GetMacPalette(m_dark);
        if (m_outsideLbl)
        {
            const wxString rawOut = outsideCnt > 0
                ? wxString::Format(wxString::FromUTF8("⚠ 检测到 %d 个对象超出当前图幅边界"), outsideCnt)
                : wxString::FromUTF8("✓ 全部对象均位于原理图页内");
            const wxString wrapped = WrapTextCjkPx(m_outsideLbl, m_outsideLbl->GetFont(), rawOut, wrapAvailW);
            const wxColour fg = outsideCnt > 0 ? pal.accentAmber : pal.accentGreen;
            const int prevLines = m_outsideLbl->GetLabel().Freq(wxS('\n'));
            if (SetStaticTextIfChanged(m_outsideLbl, wrapped, &fg) && wrapped.Freq(wxS('\n')) != prevLines)
                layoutChanged = true;
        }
        if (SetWindowShownIfChanged(m_recenterBtn, outsideCnt > 0))
            layoutChanged = true;

        const std::string pgNum   = pg.value("page_number", std::string("1"));
        const int         pgCnt   = std::max(1, pg.value("page_count", 1));
        const double      tbWMm   = pg.value("tb_width_mm", 112.0);
        const double      tbHMm   = pg.value("tb_height_mm", 18.0);
        m_tbZones                 = pg.value("tb_zones", false);

        if (m_tbMetaLbl)
        {
            char mBuf[128]{};
            std::snprintf(mBuf, sizeof(mBuf), "第 %s / %d 页 · 标题栏 %.0f×%.0f mm（右下角自适应）",
                          pgNum.c_str(), pgCnt, tbWMm, tbHMm);
            const wxString wrapped = WrapTextCjkPx(
                m_tbMetaLbl, m_tbMetaLbl->GetFont(), wxString::FromUTF8(mBuf), wrapAvailW);
            const int prevLines = m_tbMetaLbl->GetLabel().Freq(wxS('\n'));
            if (SetStaticTextIfChanged(m_tbMetaLbl, wrapped) && wrapped.Freq(wxS('\n')) != prevLines)
                layoutChanged = true;
        }

        if (m_tbStyleSeg)
        {
            const std::string stStr = pg.value("tb_style", std::string("slim3"));
            int stIdx = 0;
            if (stStr == "classic3") stIdx = 1;
            else if (stStr == "ultra2") stIdx = 2;
            m_tbStyleSeg->SetSelectedIndex(stIdx);
        }
        if (m_tbLangSeg)
        {
            const std::string lgStr = pg.value("tb_lang", std::string("zh"));
            m_tbLangSeg->SetSelectedIndex(lgStr == "en" ? 1 : 0);
        }
        if (m_tbZonesBtn)
        {
            m_tbZonesBtn->SetStatusDot(true, m_tbZones);
            m_tbZonesBtn->SetActive(m_tbZones);
        }
        if (m_tbDateModeSeg)
        {
            const std::string dmStr = pg.value("date_mode", std::string("auto_date"));
            int dmIdx = 0;
            if (dmStr == "auto_dt") dmIdx = 1;
            else if (dmStr == "fixed") dmIdx = 2;
            m_tbDateModeSeg->SetSelectedIndex(dmIdx);
        }

        syncTbField(m_titleInput, "title", "title_auto", "留空自动取当前图纸页名");
        syncTbField(m_projectInput, "project_name", "project_name_auto", "留空自动取当前工程名");
        syncTbField(m_companyInput, "company", "company_auto", "公司/单位（自动记住）");
        syncTbField(m_revInput, "rev", "rev_auto", "V1.0");
        syncTbField(m_authorInput, "author", "author_auto", "自动");
        syncTbField(m_reviewerInput, "reviewer", "reviewer_auto", "选填");
        syncTbField(m_notesInput, "notes", "notes_auto", "选填");
        syncTbField(m_dateInput, "date", "date_auto", "自动日期");

        if (m_statusMsgLbl && m_statusMsgLbl->IsShown() && !m_lastStatusErrRaw.IsEmpty())
        {
            const wxString wrappedErr = WrapTextCjkPx(
                m_statusMsgLbl, m_statusMsgLbl->GetFont(), m_lastStatusErrRaw, wrapAvailW);
            if (SetStaticTextIfChanged(m_statusMsgLbl, wrappedErr))
                layoutChanged = true;
        }

        m_syncing = false;
        if (layoutChanged)
        {
            RefreshSequoiaVerticalScroll(m_scroll);
        }
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const SequoiaInspectorColors c   = GetSequoiaInspectorColors();
        const MacThemePalette        pal = GetMacPalette(aDark);
        SetBackgroundColour(c.chromeBg);
        if (m_titleLbl)
        {
            m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5));
            m_titleLbl->SetBackgroundColour(c.chromeBg);
            m_titleLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_badge)
        {
            m_badge->SetBackgroundColour(c.chromeBg);
            m_badge->ApplyTheme(aDark);
        }
        if (m_scroll) m_scroll->SetBackgroundColour(c.chromeBg);
        for (auto* sec : m_secHeaders) if (sec) sec->ApplyTheme(aDark);
        for (auto* card : m_sectionCards) if (card) card->SetCardColours(c.cardBg, c.cardBorder);
        for (auto* lbl : m_formLabels)
        {
            if (lbl) RefreshSequoiaFormLabelFont(lbl, c.cardBg, c.textSecondary, 48);
        }
        for (auto* lbl : m_secondaryLabels)
        {
            if (lbl)
            {
                lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
                lbl->SetBackgroundColour(c.cardBg);
                lbl->SetForegroundColour(c.textSecondary);
            }
        }
        if (m_outsideLbl)
        {
            m_outsideLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            m_outsideLbl->SetBackgroundColour(c.cardBg);
        }
        if (m_statusMsgLbl)
        {
            m_statusMsgLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            m_statusMsgLbl->SetBackgroundColour(c.cardBg);
            m_statusMsgLbl->SetForegroundColour(pal.accentAmber);
        }
        for (auto& inp : m_allInputs) ApplyRoundedInputTheme(inp, aDark);
        for (auto* btn : m_innerBtns)
        {
            if (btn)
            {
                btn->SetBackgroundColour(c.cardBg);
                btn->ApplyTheme(aDark);
            }
        }
        if (m_isoSeg)
        {
            m_isoSeg->SetBackgroundColour(c.cardBg);
            m_isoSeg->ApplyTheme(aDark);
        }
        if (m_oriSeg)
        {
            m_oriSeg->SetBackgroundColour(c.cardBg);
            m_oriSeg->ApplyTheme(aDark);
        }
        for (auto* seg : {m_tbStyleSeg, m_tbLangSeg, m_tbDateModeSeg})
        {
            if (seg)
            {
                seg->SetBackgroundColour(c.cardBg);
                seg->ApplyTheme(aDark);
            }
        }
        m_hasLastPage = false;
        SyncScrollWidthClamp(m_scroll);
        Refresh(false);
    }

private:
    MacCardPanel* addSection(wxBoxSizer* aTargetSz, const std::string& aTitle, bool aDefaultExpanded = true)
    {
        auto* card = new MacCardPanel(m_scroll, 10);
        auto* hdr  = new InspectorSectionHeader(
            m_scroll, aTitle, m_dark, aDefaultExpanded,
            [this, card](bool aExp) {
                ToggleInspectorSectionSmooth(m_scroll, this, card, aExp);
            });
        aTargetSz->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
        aTargetSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(3));
        card->Show(aDefaultExpanded);
        m_secHeaders.push_back(hdr);
        m_sectionCards.push_back(card);
        return card;
    }

    wxStaticText* makeFormLabel(wxWindow* aParent, const std::string& aText, int aWidthDip = 46)
    {
        auto* st = new wxStaticText(aParent, wxID_ANY, wxString::FromUTF8(aText),
                                    wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
        LixteenSetWindowFontRole(st, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        const int scaledMin = FromDIP(LixteenScaleUiDip(aWidthDip));
        const int naturalW  = st->GetBestSize().x + FromDIP(2);
        st->SetMinSize(wxSize(std::max(scaledMin, naturalW), -1));
        m_formLabels.push_back(st);
        return st;
    }

    void commitCustomSize()
    {
        if (m_syncing || !m_wInput.ctrl || !m_hInput.ctrl) return;
        double wMm = 0.0, hMm = 0.0;
        if (!m_wInput.ctrl->GetValue().ToCDouble(&wMm) || !m_hInput.ctrl->GetValue().ToCDouble(&hMm))
            return;
        commitPagePatch({{"size_code", "User"}, {"width_mm", wMm}, {"height_mm", hMm}});
    }

    void commitPagePatch(nlohmann::json aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["target"] = "page";
        std::string err;
        const bool ok = m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err);
        if (m_statusMsgLbl)
        {
            if (!ok && !err.empty())
            {
                m_lastStatusErrRaw = wxString::FromUTF8(err);
                const int availW   = std::max(
                    FromDIP(140),
                    (m_scroll ? m_scroll->GetClientSize().x : GetClientSize().x) - FromDIP(38));
                const wxString wrapped = WrapTextCjkPx(
                    m_statusMsgLbl, m_statusMsgLbl->GetFont(), m_lastStatusErrRaw, availW);
                const bool txtCh = SetStaticTextIfChanged(m_statusMsgLbl, wrapped);
                const bool visCh = SetWindowShownIfChanged(m_statusMsgLbl, true);
                if (txtCh || visCh) m_statusLayoutDirty = true;
            }
            else
            {
                m_lastStatusErrRaw.clear();
                if (SetWindowShownIfChanged(m_statusMsgLbl, false))
                    m_statusLayoutDirty = true;
            }
        }
        if (!ok) m_hasLastPage = false;
        nlohmann::json st;
        if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
            UpdateFromStateJson(st);
    }

    LIXTEEN_WORKBENCH_HOST*              m_host             = nullptr;
    KIWAY_PLAYER*                        m_ownerPlayer      = nullptr;
    bool                                 m_dark             = true;
    bool                                 m_syncing          = false;
    bool                                 m_portrait         = false;
    bool                                 m_pageProtect      = true;
    bool                                 m_tbZones          = false;
    bool                                 m_hasLastPage      = false;
    bool                                 m_statusLayoutDirty = false;
    int                                  m_lastWrapW        = 0;
    nlohmann::json                       m_lastPageJson;
    wxString                             m_lastStatusErrRaw;
    wxStaticText*                        m_titleLbl         = nullptr;
    MacStatusBadge*                      m_badge            = nullptr;
    wxScrolledWindow*                    m_scroll           = nullptr;
    MacSegmentedControl*                 m_isoSeg           = nullptr;
    MacSegmentedControl*                 m_oriSeg           = nullptr;
    MacSegmentedControl*                 m_tbStyleSeg       = nullptr;
    MacSegmentedControl*                 m_tbLangSeg        = nullptr;
    MacSegmentedControl*                 m_tbDateModeSeg    = nullptr;
    RoundedInputBox                      m_wInput;
    RoundedInputBox                      m_hInput;
    RoundedInputBox                      m_titleInput;
    RoundedInputBox                      m_projectInput;
    RoundedInputBox                      m_revInput;
    RoundedInputBox                      m_companyInput;
    RoundedInputBox                      m_authorInput;
    RoundedInputBox                      m_reviewerInput;
    RoundedInputBox                      m_notesInput;
    RoundedInputBox                      m_dateInput;
    MacToolbarButton*                    m_applyCustomBtn   = nullptr;
    MacToolbarButton*                    m_autoFitIsoBtn    = nullptr;
    MacToolbarButton*                    m_autoFitCustomBtn = nullptr;
    MacToolbarButton*                    m_protectBtn       = nullptr;
    MacToolbarButton*                    m_recenterBtn      = nullptr;
    MacToolbarButton*                    m_tbZonesBtn       = nullptr;
    MacToolbarButton*                    m_nowDateBtn       = nullptr;
    MacToolbarButton*                    m_syncAllBtn       = nullptr;
    MacToolbarButton*                    m_resetAutoBtn     = nullptr;
    MacToolbarButton*                    m_fullSetupBtn     = nullptr;
    MacToolbarButton*                    m_focusCornerBtn   = nullptr;
    wxStaticText*                        m_contentSizeLbl   = nullptr;
    wxStaticText*                        m_tbMetaLbl        = nullptr;
    wxStaticText*                        m_outsideLbl       = nullptr;
    wxStaticText*                        m_statusMsgLbl     = nullptr;
    std::vector<InspectorSectionHeader*> m_secHeaders;
    std::vector<MacCardPanel*>           m_sectionCards;
    std::vector<wxStaticText*>           m_formLabels;
    std::vector<wxStaticText*>           m_secondaryLabels;
    std::vector<RoundedInputBox>         m_allInputs;
    std::vector<MacToolbarButton*>       m_innerBtns;
};

}  // namespace

LIXTEEN_MULTI_ALIGN_BAR* CreateMultiAlignBar(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer)
{
    return new MultiAlignBarImpl(aParent, aHost, aOwnerPlayer);
}

LIXTEEN_FIELD_INSPECTOR_PANEL* CreateFieldInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer)
{
    return new FieldInspectorPanelImpl(aParent, aHost, aOwnerPlayer);
}

LIXTEEN_SCH_PAGE_INSPECTOR_PANEL* CreateSchPageInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer)
{
    return new SchPageInspectorPanelImpl(aParent, aHost, aOwnerPlayer);
}

}  // namespace lixteen::wb
