#include <lixteen/util/length_text.h>
#include "kicad_wb/lixteen_settings_center_dialog.h"

#include "kicad_wb/cloud/lixteen_cloud_account_panel.h"
#include "kicad_wb/cloud/lixteen_cloud_avatar_widgets.h"
#include "kicad_wb/lixteen_hotkeys_dialog.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_settings_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/fs.h"

#include <api/api_server.h>
#include <confirm.h>
#include <eda_base_frame.h>
#include <font/font.h>
#include <class_draw_panel_gal.h>
#include <kicad_manager_frame.h>
#include <frame_type.h>
#include <json_common.h>
#include <kidialog.h>
#include <kiway.h>
#include <kiway_mail.h>
#include <kiway_player.h>
#include <lixteen_graphics_profile.h>
#include <lixteen_snap_runtime.h>
#include <paths.h>
#include <pgm_base.h>
#include <python_manager.h>
#include <settings/color_settings.h>
#include <settings/common_settings.h>
#include <settings/common_settings_internals.h>
#include <settings/settings_manager.h>

#include <wx/app.h>
#include <wx/weakref.h>
#include <wx/dialog.h>
#include <wx/dirdlg.h>
#include <wx/wupdlock.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/scrolwin.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/stattext.h>
#include <wx/utils.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace lixteen::wb
{

namespace
{

struct MeanderProfileUi
{
    double minA        = 0.25;
    double maxA        = 1.00;
    double spacing     = 0.60;
    double step        = 0.10;
    int    radiusPct   = 80;
    bool   rounded     = true;
    bool   singleSided = false;
};

std::filesystem::path GetPcbSilkFontPrefsPath()
{
    return std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "lixteen_pcb_silk_font.json";
}

std::string LoadPersistedPcbSilkFont()
{
    std::error_code ec;
    const std::filesystem::path path = GetPcbSilkFontPrefsPath();
    if (std::filesystem::exists(path, ec))
    {
        std::ifstream ifs(path, std::ios::binary);
        if (ifs)
        {
            const nlohmann::json j = nlohmann::json::parse(ifs, nullptr, false);
            if (j.is_object() && j.contains("pcb_silk_font") && j["pcb_silk_font"].is_string())
            {
                const std::string saved = j["pcb_silk_font"].get<std::string>();
                if (!saved.empty() && saved != "Times New Roman")
                    return saved;
            }
        }
    }
    const std::string current = std::string(KIFONT::FONT::GetPreferredPcbSilkFontName().ToUTF8());
    return (current.empty() || current == "Times New Roman") ? std::string("KiCad Font") : current;
}

void SavePersistedPcbSilkFont(const std::string& aFontName)
{
    std::error_code ec;
    const std::filesystem::path path = GetPcbSilkFontPrefsPath();
    std::filesystem::create_directories(path.parent_path(), ec);
    nlohmann::json j = {{"pcb_silk_font", aFontName}};
    const std::string payload = j.dump(2);
    const std::filesystem::path tmpPath = path.string() + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs) return;
        ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        ofs.flush();
        if (!ofs.good()) return;
    }
    std::filesystem::rename(tmpPath, path, ec);
    if (ec)
    {
        std::error_code rmEc;
        std::filesystem::remove(path, rmEc);
        std::filesystem::rename(tmpPath, path, ec);
    }
}

// Sidebar navigation item painted cleanly with zero Win32 flicker
class SettingsNavButton : public wxControl
{
public:
    SettingsNavButton(wxWindow* aParent, const wxString& aLabel, MacIconId aIcon,
                      const wxString& aBadge = wxEmptyString)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_label(aLabel)
        , m_badge(aBadge)
        , m_icon(aIcon)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        SetMinSize(wxSize(FromDIP(184), FromDIP(34)));
        Bind(wxEVT_PAINT, &SettingsNavButton::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            if (m_onClick) m_onClick();
        });
    }

    void SetActive(bool aActive)
    {
        if (m_active != aActive)
        {
            m_active = aActive;
            Refresh(false);
        }
    }
    void SetOnClick(std::function<void()> aFn) { m_onClick = std::move(aFn); }

protected:
    wxSize DoGetBestSize() const override { return wxSize(FromDIP(188), FromDIP(34)); }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.subBarBg));
        dc.Clear();
        if (sz.x < 20 || sz.y < 14) return;

        const wxFont f = LixteenMakeUiFont(m_active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_SEMIBOLD, -0.5);
        const wxFont bf = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.5);
        std::vector<std::tuple<wxString, wxFont, wxColour, int, int>> runs;
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            if (m_active || m_hovered)
            {
                const wxColour fill = m_active ? pal.accentBlueSoftBg : pal.btnHoverBg;
                const wxColour rim  = m_active ? pal.pillActiveBorder : wxNullColour;
                gc->SetBrush(gc->CreateBrush(wxBrush(fill)));
                if (rim.IsOk())
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rim, 1.0)));
                else
                    gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(0.5, 1.0, sz.x - 1.0, sz.y - 2.0, FromDIP(8));
            }

            const wxColour fg = m_active ? pal.accent : pal.textPrimary;
            int tx = FromDIP(10);
            if (m_icon != MacIconId::None)
            {
                const double icoSz = FromDIP(14);
                DrawMacVectorIcon(*gc, m_icon, tx, (sz.y - icoSz) * 0.5, icoSz, fg, 1.55);
                tx += FromDIP(20);
            }

            int bwReserve = 0;
            if (!m_badge.IsEmpty())
            {
                dc.SetFont(bf);
                int gw = 0, gh = 0;
                dc.GetTextExtent(m_badge, &gw, &gh);
                const int pw = gw + FromDIP(10);
                const int ph = gh + FromDIP(3);
                const int px = sz.x - FromDIP(8) - pw;
                const int py = (sz.y - ph) / 2;
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentGreenSoftBg)));
                gc->DrawRoundedRectangle(px, py, pw, ph, ph * 0.5);
                runs.emplace_back(m_badge, bf, pal.statusGreen, px + FromDIP(5), py + FromDIP(1));
                bwReserve = pw + FromDIP(10);
            }

            dc.SetFont(f);
            int tw = 0, th = 0;
            wxString fitted = wxControl::Ellipsize(m_label, dc, wxELLIPSIZE_END,
                                                   std::max(24, sz.x - tx - FromDIP(8) - bwReserve));
            dc.GetTextExtent(fitted, &tw, &th);
            runs.emplace_back(fitted, f, fg, tx, (sz.y - th) / 2);
        }

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        for (const auto& [txt, font, col, rx, ry] : runs)
        {
            dc.SetFont(font);
            dc.SetTextForeground(col);
            dc.DrawText(txt, rx, ry);
        }
    }

    wxString              m_label;
    wxString              m_badge;
    MacIconId             m_icon    = MacIconId::None;
    bool                  m_active  = false;
    bool                  m_hovered = false;
    std::function<void()> m_onClick;
};

// macOS Sequoia System Settings top Apple Account profile card pinned at the top of the sidebar
class AppleAccountSidebarCard : public wxControl
{
public:
    AppleAccountSidebarCard(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_host(aHost)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        SetMinSize(wxSize(FromDIP(184), FromDIP(60)));
        RefreshFromHost();
        Bind(wxEVT_PAINT, &AppleAccountSidebarCard::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&)
        {
            if (m_onClick) m_onClick();
        });
    }

    void SetActive(bool aActive)
    {
        if (m_active != aActive)
        {
            m_active = aActive;
            Refresh(false);
        }
    }

    void SetOnClick(std::function<void()> aFn) { m_onClick = std::move(aFn); }

    void RefreshFromHost()
    {
        const auto sess = m_host ? m_host->GetCloudAccountSession() : std::nullopt;
        m_signedIn      = sess.has_value() && !sess->session_token.empty();
        if (m_signedIn)
        {
            m_displayName = sess->user.name.empty() ? sess->user.email : sess->user.name;
            m_email       = sess->user.email;
            m_imageValue  = sess->user.image;
            const auto cfg = m_host->GetCloudSyncSettings();
            if (m_host->HasCloudSyncConflict())
                m_subtitle = "云端冲突 · 请处理";
            else if (cfg.last_synced_revision > 0)
                m_subtitle = "ViaLeap 账号 · 已同步";
            else
                m_subtitle = "ViaLeap 账号";
            m_hasConflict = m_host->HasCloudSyncConflict();
            m_syncBusy    = m_host->IsCloudSyncBusy();
        }
        else
        {
            m_displayName = "登录 ViaLeap 账号";
            m_email.clear();
            m_imageValue.clear();
            m_subtitle    = "与 Browser 同步头像与设置";
            m_hasConflict = false;
            m_syncBusy    = false;
        }
        if (m_cachedPhotoKey != m_imageValue)
        {
            m_cachedPhotoKey = m_imageValue;
            m_cachedPhoto    = wxNullBitmap;
            if (lixteen::cloud::IsSafeCloudAvatarDataUrl(m_imageValue))
            {
                DecodeCloudAvatarBitmap(m_imageValue, m_cachedPhoto);
            }
        }
        Refresh(false);
    }

protected:
    wxSize DoGetBestSize() const override { return wxSize(FromDIP(188), FromDIP(60)); }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.subBarBg));
        dc.Clear();
        if (sz.x < 40 || sz.y < 36) return;

        const wxFont nameF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.3);
        const wxFont subF  = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.8);
        wxString     fitName;
        wxString     fitSub;
        int          tx = 0, nameY = 0, subY = 0;

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            if (m_active || m_hovered)
            {
                const wxColour fill = m_active ? pal.accentBlueSoftBg : pal.btnHoverBg;
                const wxColour rim  = m_active ? pal.pillActiveBorder : wxNullColour;
                gc->SetBrush(gc->CreateBrush(wxBrush(fill)));
                if (rim.IsOk())
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rim, 1.0)));
                else
                    gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(0.5, 1.0, sz.x - 1.0, sz.y - 2.0, FromDIP(10));
            }

            const double avD = FromDIP(38);
            const double avX = FromDIP(9);
            const double avY = (sz.y - avD) * 0.5;
            if (m_signedIn)
            {
                DrawCloudAvatarCircle(*gc, dc, avX, avY, avD, m_displayName, m_email, m_imageValue,
                                      m_cachedPhoto.IsOk() ? &m_cachedPhoto : nullptr, pal);

                // Subtle bottom-right sync status dot with cutout ring
                const double   dotD   = FromDIP(8);
                const double   dotX   = avX + avD - dotD + FromDIP(1);
                const double   dotY   = avY + avD - dotD + FromDIP(1);
                const wxColour ringBg = m_active ? pal.accentBlueSoftBg : (m_hovered ? pal.btnHoverBg : pal.subBarBg);
                const wxColour dotCol = m_syncBusy ? pal.accent : (m_hasConflict ? pal.statusAmber : pal.statusGreen);
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(ringBg)));
                gc->DrawEllipse(dotX - 1.6, dotY - 1.6, dotD + 3.2, dotD + 3.2);
                gc->SetBrush(gc->CreateBrush(wxBrush(dotCol)));
                gc->DrawEllipse(dotX, dotY, dotD, dotD);
            }
            else
            {
                DrawCloudGuestAvatarCircle(*gc, avX, avY, avD, pal);
            }

            tx               = static_cast<int>(avX + avD) + FromDIP(10);
            const int availW = std::max(28, sz.x - tx - FromDIP(8));

            dc.SetFont(nameF);
            fitName = wxControl::Ellipsize(wxString::FromUTF8(m_displayName), dc, wxELLIPSIZE_END, availW);
            int nw = 0, nh = 0;
            dc.GetTextExtent(fitName, &nw, &nh);

            dc.SetFont(subF);
            fitSub = wxControl::Ellipsize(wxString::FromUTF8(m_subtitle), dc, wxELLIPSIZE_END, availW);
            int sw = 0, sh = 0;
            dc.GetTextExtent(fitSub, &sw, &sh);

            const int gap   = FromDIP(2);
            const int totH  = nh + gap + sh;
            nameY           = (sz.y - totH) / 2;
            subY            = nameY + nh + gap;
        }

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetFont(nameF);
        dc.SetTextForeground(m_active ? pal.accent : pal.textPrimary);
        dc.DrawText(fitName, tx, nameY);

        dc.SetFont(subF);
        dc.SetTextForeground(pal.textSecondary);
        dc.DrawText(fitSub, tx, subY);
    }

    LIXTEEN_WORKBENCH_HOST* m_host        = nullptr;
    bool                    m_signedIn    = false;
    bool                    m_hasConflict = false;
    bool                    m_syncBusy    = false;
    bool                    m_active      = false;
    bool                    m_hovered     = false;
    std::string             m_displayName;
    std::string             m_email;
    std::string             m_imageValue;
    std::string             m_subtitle;
    std::string             m_cachedPhotoKey;
    wxBitmap                m_cachedPhoto;
    std::function<void()>   m_onClick;
};

// Fast O(L) pixel-accurate CJK + ASCII line wrapper for responsive Settings Center text
wxString WrapSettingsTextPx(wxWindow* aWin, const wxFont& aFont, const wxString& aText, int aMaxPx)
{
    if (!aWin || aText.IsEmpty()) return aText;
    const int limitPx = std::max(aWin->FromDIP(96), aMaxPx);
    wxInfoDC dc(aWin);
    dc.SetFont(aFont.IsOk() ? aFont : aWin->GetFont());

    wxString out;
    size_t   pos = 0;
    while (pos <= aText.length())
    {
        const size_t   nl   = aText.find(wxS('\n'), pos);
        const wxString para = (nl == wxString::npos) ? aText.Mid(pos) : aText.Mid(pos, nl - pos);
        if (!out.IsEmpty()) out += wxS('\n');

        if (para.IsEmpty())
        {
            if (nl == wxString::npos) break;
            pos = nl + 1;
            continue;
        }

        int fullW = 0, fullH = 0;
        dc.GetTextExtent(para, &fullW, &fullH);
        if (fullW <= limitPx)
        {
            out += para;
        }
        else
        {
            wxArrayInt extents;
            if (dc.GetPartialTextExtents(para, extents) && extents.size() == para.length())
            {
                size_t lineStart  = 0;
                int    baseExtent = 0;
                while (lineStart < para.length())
                {
                    size_t i = lineStart;
                    while (i < para.length() && (extents[i] - baseExtent) <= limitPx)
                    {
                        ++i;
                    }
                    if (i == lineStart) ++i;
                    if (lineStart > 0) out += wxS('\n');
                    out += para.Mid(lineStart, i - lineStart);
                    while (i < para.length() && para[i] == wxS(' ')) ++i;
                    lineStart  = i;
                    baseExtent = (lineStart > 0) ? extents[lineStart - 1] : 0;
                }
            }
            else
            {
                out += para;
            }
        }
        if (nl == wxString::npos) break;
        pos = nl + 1;
    }
    return out;
}

void EnableProportionalSegmentsRecursive(wxSizer* aSizer)
{
    if (!aSizer) return;
    for (wxSizerItem* item : aSizer->GetChildren())
    {
        if (!item) continue;
        if (wxWindow* w = item->GetWindow())
        {
            if (auto* seg = dynamic_cast<MacSegmentedControl*>(w))
            {
                seg->SetProportionalSegments(true);
            }
        }
        else if (wxSizer* sub = item->GetSizer())
        {
            EnableProportionalSegmentsRecursive(sub);
        }
    }
}

bool SizerHasFlexibleChild(wxSizer* aSizer)
{
    if (!aSizer) return false;
    for (wxSizerItem* item : aSizer->GetChildren())
    {
        if (item && item->GetProportion() > 0) return true;
    }
    return false;
}

// Viewport-locked responsive scrolled settings page:
// - Never overflows horizontally past the vertical scrollbar
// - Dynamically wraps titles/hints and stacks wide setting rows cleanly when narrowed
class ResponsiveSettingsScrollPage : public wxScrolledWindow
{
public:
    struct CachedParagraphExtents
    {
        wxString   para;
        wxArrayInt extents;
        int        fullW = 0;
    };

    struct CachedTextMeasure
    {
        std::vector<CachedParagraphExtents> paras;
        int                                 dpiY       = 0;
        int                                 fontTenths = 0;
        bool                                valid      = false;
    };

    struct RowRecord
    {
        wxBoxSizer*       outerRow           = nullptr;
        wxStaticText*     titleLbl           = nullptr;
        wxString          rawTitle;
        CachedTextMeasure titleMeasure;
        wxStaticText*     hintLbl            = nullptr;
        wxString          rawHint;
        CachedTextMeasure hintMeasure;
        wxWindow*         rightCtrl          = nullptr;
        wxSizer*          rightSizer         = nullptr;
        wxSize            origMinSz          = wxDefaultSize;
        wxSize            origMaxSz          = wxDefaultSize;
        int               cachedRightNatW    = -1;
        int               cachedRightNatDpiY = 0;
        bool              isStacked          = false;
        bool              clampedW           = false;
    };

    explicit ResponsiveSettingsScrollPage(wxWindow* aParent)
        : wxScrolledWindow(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                           wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN)
        , m_resizeTimer(this)
    {
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        SetBackgroundColour(pal.surfaceBg);
        SetForegroundColour(pal.textPrimary);
        SetScrollRate(0, FromDIP(16));
        SetMinSize(wxSize(FromDIP(320), FromDIP(200)));

        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
            wxPaintDC dc(this);
            dc.SetBackground(wxBrush(GetBackgroundColour()));
            dc.Clear();
        });
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            if (!IsBeingDeleted())
            {
                ReflowToViewport(false);
            }
        }, m_resizeTimer.GetId());
        Bind(wxEVT_SIZE, [this](wxSizeEvent& /*aEvt*/) {
            if (!IsShownOnScreen())
            {
                ReflowToViewport(false);
                return;
            }
            const int curW = GetClientSize().x;
            if (curW == m_lastReflowW)
            {
                AdjustScrollbars();
                return;
            }
            m_resizeTimer.Stop();
            ReflowToViewport(false);
            Refresh(false);
        });
        Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt) {
            aEvt.Skip();
            m_subtitleMeasure.valid = false;
            for (auto& r : m_rows)
            {
                r.titleMeasure.valid = false;
                r.hintMeasure.valid  = false;
                r.cachedRightNatW    = -1;
            }
            ReflowToViewport(true);
        });
    }

    void SetSubtitleLabel(wxStaticText* aLbl, const wxString& aRaw)
    {
        m_subtitleLbl           = aLbl;
        m_rawSubtitle           = aRaw;
        m_subtitleMeasure.valid = false;
    }

    void RegisterRow(RowRecord aRec)
    {
        if (aRec.rightCtrl)
        {
            aRec.origMinSz = aRec.rightCtrl->GetMinSize();
            aRec.origMaxSz = aRec.rightCtrl->GetMaxSize();
        }
        m_rows.push_back(std::move(aRec));
    }

    void FitInside() override
    {
        if (GetClientSize().x > FromDIP(120))
        {
            ReflowToViewport(true);
        }
        else
        {
            wxScrolledWindow::FitInside();
        }
    }

    void ReflowToViewport(bool aForce = false)
    {
        if (m_reflowing) return;
        const wxSize cli = GetClientSize();
        if (cli.x <= FromDIP(120)) return;
        if (!aForce && m_lastReflowW == cli.x) return;

        m_reflowing       = true;
        m_lastReflowW     = cli.x;
        const int curDpiY = GetDPI().y;
        const int curTenths = LixteenGetUiFontTenths();

        std::unique_ptr<wxInfoDC> sharedDc;
        auto getSharedDc = [&]() -> wxInfoDC&
        {
            if (!sharedDc)
            {
                sharedDc = std::make_unique<wxInfoDC>(this);
            }
            return *sharedDc;
        };

        auto wrapCachedText = [&](wxWindow* aLbl, const wxString& aRaw, CachedTextMeasure& aCache, int aMaxPx) -> wxString
        {
            if (!aLbl || aRaw.IsEmpty()) return aRaw;
            const int limitPx = std::max(FromDIP(96), aMaxPx);
            if (!aCache.valid || aCache.dpiY != curDpiY || aCache.fontTenths != curTenths)
            {
                aCache.paras.clear();
                wxInfoDC& dc = getSharedDc();
                const wxFont f = aLbl->GetFont();
                dc.SetFont(f.IsOk() ? f : GetFont());
                size_t pos = 0;
                while (pos <= aRaw.length())
                {
                    const size_t   nl   = aRaw.find(wxS('\n'), pos);
                    const wxString para = (nl == wxString::npos) ? aRaw.Mid(pos) : aRaw.Mid(pos, nl - pos);
                    CachedParagraphExtents pe;
                    pe.para = para;
                    if (!para.IsEmpty())
                    {
                        if (dc.GetPartialTextExtents(para, pe.extents) && !pe.extents.empty())
                        {
                            pe.fullW = pe.extents.back();
                        }
                        else
                        {
                            int fw = 0, fh = 0;
                            dc.GetTextExtent(para, &fw, &fh);
                            pe.fullW = fw;
                        }
                    }
                    aCache.paras.push_back(std::move(pe));
                    if (nl == wxString::npos) break;
                    pos = nl + 1;
                }
                aCache.dpiY       = curDpiY;
                aCache.fontTenths = curTenths;
                aCache.valid      = true;
            }

            // Pure O(lines * log L) binary search in RAM — ZERO Win32 GetDC/GDI calls during live resize!
            wxString out;
            out.Alloc(aRaw.length() + 8);
            for (size_t pi = 0; pi < aCache.paras.size(); ++pi)
            {
                if (pi > 0) out += wxS('\n');
                const auto& pe = aCache.paras[pi];
                if (pe.para.IsEmpty() || pe.fullW <= limitPx || pe.extents.size() != pe.para.length())
                {
                    out += pe.para;
                    continue;
                }
                size_t lineStart  = 0;
                int    baseExtent = 0;
                while (lineStart < pe.para.length())
                {
                    const int targetMax = baseExtent + limitPx;
                    auto it = std::upper_bound(pe.extents.begin() + static_cast<std::ptrdiff_t>(lineStart),
                                               pe.extents.end(),
                                               targetMax);
                    size_t i = static_cast<size_t>(it - pe.extents.begin());
                    if (i == lineStart) ++i;
                    if (lineStart > 0) out += wxS('\n');
                    out += pe.para.Mid(lineStart, i - lineStart);
                    while (i < pe.para.length() && pe.para[i] == wxS(' ')) ++i;
                    lineStart  = i;
                    baseExtent = (lineStart > 0) ? pe.extents[lineStart - 1] : 0;
                }
            }
            return out;
        };

        bool anyStructureOrWrapChanged = aForce;
        // NOTE: Never wrap live ReflowToViewport in wxWindowUpdateLocker(this) — wxWindowMSW::DoThaw()
        // fires ::RedrawWindow(RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME), erasing all 78
        // controls even when only 1 label wrapped!
        auto ensureFrozen = []() {};

        const int pagePad = FromDIP(18);
        const int subW    = std::max(FromDIP(160), cli.x - pagePad * 2);
        if (m_subtitleLbl && !m_rawSubtitle.IsEmpty())
        {
            const wxString wrapped = wrapCachedText(m_subtitleLbl, m_rawSubtitle, m_subtitleMeasure, subW);
            if (m_subtitleLbl->GetLabel() != wrapped)
            {
                ensureFrozen();
                m_subtitleLbl->SetLabel(wrapped);
                m_subtitleLbl->InvalidateBestSize();
                anyStructureOrWrapChanged = true;
            }
        }

        const int cardInnerW  = std::max(FromDIP(220), cli.x - FromDIP(28) - FromDIP(22) - FromDIP(4));
        const int minTextColW = FromDIP(200);
        const int colGap      = FromDIP(12);
        const int stackGap    = FromDIP(8);

        for (auto& rec : m_rows)
        {
            if (!rec.outerRow) continue;
            bool rowMutated = false;

            int rightNaturalW = 0;
            if (rec.cachedRightNatW >= 0 && rec.cachedRightNatDpiY == curDpiY && !aForce)
            {
                rightNaturalW = rec.cachedRightNatW;
            }
            else
            {
                if (rec.rightCtrl)
                {
                    if (rec.clampedW)
                    {
                        ensureFrozen();
                        rec.rightCtrl->SetMinSize(rec.origMinSz);
                        rec.rightCtrl->SetMaxSize(rec.origMaxSz);
                        rec.rightCtrl->InvalidateBestSize();
                        rec.clampedW = false;
                        rowMutated   = true;
                    }
                    rightNaturalW = rec.rightCtrl->GetBestSize().x;
                }
                else if (rec.rightSizer)
                {
                    rightNaturalW = rec.rightSizer->CalcMin().x;
                }
                rec.cachedRightNatW    = rightNaturalW;
                rec.cachedRightNatDpiY = curDpiY;
            }

            const bool wantStack = (rightNaturalW > 0) &&
                                   (rightNaturalW + minTextColW + colGap > cardInnerW);
            if (wantStack != rec.isStacked)
            {
                ensureFrozen();
                rec.isStacked = wantStack;
                rowMutated    = true;
                rec.outerRow->SetOrientation(wantStack ? wxVERTICAL : wxHORIZONTAL);
                if (wxSizerItem* infoItem = rec.outerRow->GetItem(static_cast<size_t>(0)))
                {
                    infoItem->SetProportion(wantStack ? 0 : 1);
                    infoItem->SetFlag(wantStack ? wxEXPAND : (wxALIGN_CENTER_VERTICAL | wxRIGHT));
                    infoItem->SetBorder(wantStack ? 0 : colGap);
                }
                if (rec.outerRow->GetItemCount() > 1)
                {
                    if (wxSizerItem* rightItem = rec.outerRow->GetItem(static_cast<size_t>(1)))
                    {
                        if (wantStack)
                        {
                            const bool expandRight = rec.rightSizer && SizerHasFlexibleChild(rec.rightSizer);
                            rightItem->SetProportion(0);
                            rightItem->SetFlag((expandRight ? wxEXPAND : wxALIGN_LEFT) | wxTOP);
                            rightItem->SetBorder(stackGap);
                        }
                        else
                        {
                            rightItem->SetProportion(0);
                            rightItem->SetFlag(wxALIGN_CENTER_VERTICAL);
                            rightItem->SetBorder(0);
                        }
                    }
                }
            }

            if (rec.rightCtrl)
            {
                const bool wantClamp = (rightNaturalW > cardInnerW);
                if (wantClamp)
                {
                    const int h = rec.origMinSz.y > 0 ? rec.origMinSz.y : rec.rightCtrl->GetBestSize().y;
                    if (!rec.clampedW || rec.rightCtrl->GetMinSize().x != cardInnerW)
                    {
                        ensureFrozen();
                        rec.rightCtrl->SetMinSize(wxSize(cardInnerW, h));
                        rec.rightCtrl->SetMaxSize(wxSize(cardInnerW, rec.origMaxSz.y > 0 ? rec.origMaxSz.y : -1));
                        rec.clampedW = true;
                        rowMutated   = true;
                    }
                }
                else if (rec.clampedW)
                {
                    ensureFrozen();
                    rec.rightCtrl->SetMinSize(rec.origMinSz);
                    rec.rightCtrl->SetMaxSize(rec.origMaxSz);
                    rec.rightCtrl->InvalidateBestSize();
                    rec.clampedW = false;
                    rowMutated   = true;
                }
            }

            const int textAvailW = wantStack
                                       ? cardInnerW
                                       : std::max(FromDIP(140), cardInnerW - rightNaturalW - colGap);
            if (rec.titleLbl && !rec.rawTitle.IsEmpty())
            {
                const wxString wt = wrapCachedText(rec.titleLbl, rec.rawTitle, rec.titleMeasure, textAvailW);
                if (rec.titleLbl->GetLabel() != wt)
                {
                    ensureFrozen();
                    rec.titleLbl->SetLabel(wt);
                    rec.titleLbl->InvalidateBestSize();
                    rowMutated = true;
                }
            }
            if (rec.hintLbl && !rec.rawHint.IsEmpty())
            {
                const wxString wh = wrapCachedText(rec.hintLbl, rec.rawHint, rec.hintMeasure, textAvailW);
                if (rec.hintLbl->GetLabel() != wh)
                {
                    ensureFrozen();
                    rec.hintLbl->SetLabel(wh);
                    rec.hintLbl->InvalidateBestSize();
                    rowMutated = true;
                }
            }

            if (rowMutated)
            {
                anyStructureOrWrapChanged = true;
                for (wxWindow* p = rec.titleLbl ? rec.titleLbl->GetParent() : nullptr;
                     p && p != this;
                     p = p->GetParent())
                {
                    p->InvalidateBestSize();
                }
            }
        }

        if (anyStructureOrWrapChanged)
        {
            InvalidateBestSize();
        }

        if (wxSizer* sz = GetSizer())
        {
            const int needH = anyStructureOrWrapChanged
                                  ? std::max(cli.y, sz->CalcMin().y)
                                  : std::max(cli.y, m_lastContentMinH > 0 ? m_lastContentMinH : sz->CalcMin().y);
            if (anyStructureOrWrapChanged || m_lastContentMinH <= 0)
            {
                m_lastContentMinH = sz->GetMinSize().y;
            }
            if (GetVirtualSize() != wxSize(cli.x, needH))
            {
                SetVirtualSize(wxSize(cli.x, needH));
            }
            Layout();
        }
        m_reflowing = false;

        const int postCliX = GetClientSize().x;
        if (postCliX != cli.x && postCliX > FromDIP(120))
        {
            ReflowToViewport(false);
        }
    }

private:
    wxStaticText*          m_subtitleLbl = nullptr;
    wxString               m_rawSubtitle;
    CachedTextMeasure      m_subtitleMeasure;
    std::vector<RowRecord> m_rows;
    wxTimer                m_resizeTimer;
    long long              m_lastImmediateReflowMs = 0;
    int                    m_lastContentMinH       = -1;
    int                    m_lastReflowW           = -1;
    bool                   m_reflowing             = false;
};

ResponsiveSettingsScrollPage* FindEnclosingSettingsPage(wxWindow* aWin)
{
    for (wxWindow* cur = aWin; cur != nullptr; cur = cur->GetParent())
    {
        if (auto* p = dynamic_cast<ResponsiveSettingsScrollPage*>(cur))
        {
            return p;
        }
    }
    return nullptr;
}

// Reusable scrollable page builder with consistent Apple Sequoia card layout
ResponsiveSettingsScrollPage* MakeSettingsScrollPage(wxWindow* aParent,
                                                     const wxString& aHeading,
                                                     const wxString& aSubtitle,
                                                     wxBoxSizer*& aOutBody)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    auto* sc = new ResponsiveSettingsScrollPage(aParent);

    auto* body = new wxBoxSizer(wxVERTICAL);
    auto* hLbl = new wxStaticText(sc, wxID_ANY, aHeading);
    hLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 2.0));
    hLbl->SetForegroundColour(pal.textPrimary);
    hLbl->SetMinSize(wxSize(0, -1));
    body->Add(hLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, sc->FromDIP(18));

    auto* sLbl = new wxStaticText(sc, wxID_ANY, aSubtitle);
    sLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.2));
    sLbl->SetForegroundColour(pal.textSecondary);
    sLbl->SetMinSize(wxSize(0, -1));
    sc->SetSubtitleLabel(sLbl, aSubtitle);

    auto* subRow = new wxBoxSizer(wxHORIZONTAL);
    subRow->Add(sLbl, 1, wxEXPAND);
    body->Add(subRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, sc->FromDIP(18));
    body->GetItem(body->GetItemCount() - 1)->SetBorder(sc->FromDIP(4));
    body->AddSpacer(sc->FromDIP(10));

    sc->SetSizer(body);
    aOutBody = body;
    return sc;
}

MacCardPanel* AddSettingsCard(wxWindow* aPage,
                              wxBoxSizer* aPageBody,
                              const wxString& aTitle,
                              wxBoxSizer*& aOutCardSizer,
                              wxWindow* aRightBadge = nullptr)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    auto* card = new MacCardPanel(aPage, 11);
    card->SetCardColours(pal.cardBg, pal.hairline);
    card->SetMinSize(wxSize(0, -1));
    auto* cs = new wxBoxSizer(wxVERTICAL);

    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* tLbl   = new wxStaticText(card, wxID_ANY, aTitle);
    tLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.6));
    tLbl->SetForegroundColour(pal.textSecondary);
    tLbl->SetMinSize(wxSize(0, -1));
    hdrRow->Add(tLbl, 1, wxALIGN_CENTER_VERTICAL);
    if (aRightBadge)
    {
        aRightBadge->Reparent(card);
        hdrRow->Add(aRightBadge, 0, wxALIGN_CENTER_VERTICAL);
    }
    cs->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, aPage->FromDIP(13));
    cs->AddSpacer(aPage->FromDIP(6));

    card->SetSizer(cs);
    aPageBody->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, aPage->FromDIP(14));
    aOutCardSizer = cs;
    return card;
}

wxBoxSizer* AddSettingRow(wxWindow* aCard,
                          wxBoxSizer* aCardSizer,
                          const wxString& aLabel,
                          const wxString& aHint,
                          wxWindow* aRightCtrl,
                          bool aWithDivider = true)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    if (aWithDivider)
    {
        auto* div = new wxPanel(aCard, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        div->SetBackgroundColour(pal.hairline);
        aCardSizer->Add(div, 0, wxEXPAND | wxLEFT | wxRIGHT, aCard->FromDIP(13));
    }

    if (auto* seg = dynamic_cast<MacSegmentedControl*>(aRightCtrl))
    {
        seg->SetProportionalSegments(true);
    }

    auto* row  = new wxBoxSizer(wxHORIZONTAL);
    auto* info = new wxBoxSizer(wxVERTICAL);
    auto* lbl  = new wxStaticText(aCard, wxID_ANY, aLabel);
    lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.3));
    lbl->SetForegroundColour(pal.textPrimary);
    lbl->SetMinSize(wxSize(0, -1));
    info->Add(lbl, 0, wxEXPAND);

    wxStaticText* hint = nullptr;
    if (!aHint.IsEmpty())
    {
        hint = new wxStaticText(aCard, wxID_ANY, aHint);
        hint->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.6));
        hint->SetForegroundColour(pal.textSecondary);
        hint->SetMinSize(wxSize(0, -1));
        info->Add(hint, 0, wxEXPAND | wxTOP, aCard->FromDIP(2));
    }

    row->Add(info, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, aCard->FromDIP(12));
    if (aRightCtrl)
    {
        row->Add(aRightCtrl, 0, wxALIGN_CENTER_VERTICAL);
    }
    aCardSizer->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, aCard->FromDIP(11));

    if (auto* page = FindEnclosingSettingsPage(aCard))
    {
        ResponsiveSettingsScrollPage::RowRecord rec;
        rec.outerRow  = row;
        rec.titleLbl  = lbl;
        rec.rawTitle  = aLabel;
        rec.hintLbl   = hint;
        rec.rawHint   = aHint;
        rec.rightCtrl = aRightCtrl;
        page->RegisterRow(std::move(rec));
    }
    return row;
}

wxBoxSizer* AddSettingRowWithSizer(wxWindow* aCard,
                                   wxBoxSizer* aCardSizer,
                                   const wxString& aLabel,
                                   const wxString& aHint,
                                   wxSizer* aRightSizer,
                                   bool aWithDivider = true)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    if (aWithDivider)
    {
        auto* div = new wxPanel(aCard, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        div->SetBackgroundColour(pal.hairline);
        aCardSizer->Add(div, 0, wxEXPAND | wxLEFT | wxRIGHT, aCard->FromDIP(13));
    }

    EnableProportionalSegmentsRecursive(aRightSizer);

    auto* row  = new wxBoxSizer(wxHORIZONTAL);
    auto* info = new wxBoxSizer(wxVERTICAL);
    auto* lbl  = new wxStaticText(aCard, wxID_ANY, aLabel);
    lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.3));
    lbl->SetForegroundColour(pal.textPrimary);
    lbl->SetMinSize(wxSize(0, -1));
    info->Add(lbl, 0, wxEXPAND);

    wxStaticText* hint = nullptr;
    if (!aHint.IsEmpty())
    {
        hint = new wxStaticText(aCard, wxID_ANY, aHint);
        hint->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.6));
        hint->SetForegroundColour(pal.textSecondary);
        hint->SetMinSize(wxSize(0, -1));
        info->Add(hint, 0, wxEXPAND | wxTOP, aCard->FromDIP(2));
    }

    row->Add(info, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, aCard->FromDIP(12));
    if (aRightSizer)
    {
        row->Add(aRightSizer, 0, wxALIGN_CENTER_VERTICAL);
    }
    aCardSizer->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, aCard->FromDIP(11));

    if (auto* page = FindEnclosingSettingsPage(aCard))
    {
        ResponsiveSettingsScrollPage::RowRecord rec;
        rec.outerRow   = row;
        rec.titleLbl   = lbl;
        rec.rawTitle   = aLabel;
        rec.hintLbl    = hint;
        rec.rawHint    = aHint;
        rec.rightSizer = aRightSizer;
        page->RegisterRow(std::move(rec));
    }
    return row;
}

class LixteenSettingsCenterDialog final : public wxDialog
{
public:
    LixteenSettingsCenterDialog(wxWindow* aParent,
                                LIXTEEN_WORKBENCH_HOST* aHost,
                                SettingsCenterScope aInitialScope,
                                const std::string& aInitialPage)
        : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("ViaLeap 设置中心"),
                   wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_scope(aInitialScope)
        , m_alive(std::make_shared<std::atomic<bool>>(true))
    {
        SetName(wxS("LixteenCustomStyledDialog"));
        SetFont(LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY));
        Freeze();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        SetBackgroundColour(pal.surfaceBg);
        SetForegroundColour(pal.textPrimary);
        ApplyMacWindowTitlebarTheme(this, pal.dark);
        LixteenApplyAppWindowIcon(this);

        auto* root = new wxBoxSizer(wxVERTICAL);

        // ===== Top Title Header with Scope Switcher =====
        auto* hdr = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        hdr->SetBackgroundColour(pal.chromeBg);
        auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);

        m_headerTitle = new wxStaticText(hdr, wxID_ANY, wxString::FromUTF8("通用设置"));
        m_headerTitle->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 2.0));
        m_headerTitle->SetForegroundColour(pal.textPrimary);
        hdrRow->Add(m_headerTitle, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(16));

        m_scopeSeg = new MacSegmentedControl(
            hdr, wxID_ANY,
            {{MacIconId::SettingsGear, wxString::FromUTF8("通用设置"), wxString::FromUTF8("自动保存、语言字体、AI与维护")},
             {MacIconId::Schematic, wxString::FromUTF8("原理图设置"), wxString::FromUTF8("连线折角、节点跳线与字段模板")},
             {MacIconId::PcbBoard, wxString::FromUTF8("PCB 设置"), wxString::FromUTF8("动态铜皮、推挤泪滴、蛇形等长与透明度")}});
        m_scopeSeg->SetSegmentMetricsDip(106, 30);
        m_scopeSeg->SetAccentHighlight(true);
        m_scopeSeg->SetSelectedIndex(static_cast<int>(aInitialScope));
        m_scopeSeg->SetOnChanged([this](int aIdx) {
            switchScope(static_cast<SettingsCenterScope>(std::clamp(aIdx, 0, 2)), -1);
        });
        hdrRow->Add(m_scopeSeg, 0, wxALIGN_CENTER_VERTICAL);
        hdrRow->AddStretchSpacer(1);

        m_statusToast = new MacStatusBadge(hdr, wxString::FromUTF8("本机即时生效"), MacBadgeTone::Accent, true);
        hdrRow->Add(m_statusToast, 0, wxALIGN_CENTER_VERTICAL);

        auto* hdrWrap = new wxBoxSizer(wxVERTICAL);
        hdrWrap->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
        auto* hdrLine = new wxPanel(hdr, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        hdrLine->SetBackgroundColour(pal.hairline);
        hdrWrap->Add(hdrLine, 0, wxEXPAND);
        hdr->SetSizer(hdrWrap);
        root->Add(hdr, 0, wxEXPAND);

        // ===== Main Split Body (Left Sidebar Book + Right Page Book — Zero Flicker!) =====
        auto* bodyRow = new wxBoxSizer(wxHORIZONTAL);

        m_sidebarBook = new wxSimplebook(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        m_sidebarBook->SetBackgroundColour(pal.subBarBg);
        m_sidebarBook->SetMinSize(wxSize(FromDIP(206), -1));
        m_sidebarBook->SetMaxSize(wxSize(FromDIP(206), -1));
        bodyRow->Add(m_sidebarBook, 0, wxEXPAND);

        auto* vDiv = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(1, -1));
        vDiv->SetBackgroundColour(pal.hairline);
        bodyRow->Add(vDiv, 0, wxEXPAND);

        m_pageBook = new wxSimplebook(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        m_pageBook->SetBackgroundColour(pal.surfaceBg);
        bodyRow->Add(m_pageBook, 1, wxEXPAND);

        root->Add(bodyRow, 1, wxEXPAND);

        // Pre-allocate lightweight empty sidebar containers for the 3 scopes.
        // Scopes & Common tabs are constructed lazily on demand for instant dialog opening!
        for (int s = 0; s < 3; ++s)
        {
            m_sidebarPanels[s] = createSidebarPanel(s, m_sidebarSizers[s]);
        }

        // ===== Footer Bar =====
        auto* foot = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        foot->SetBackgroundColour(pal.chromeBg);
        auto* footWrap = new wxBoxSizer(wxVERTICAL);
        auto* fLine = new wxPanel(foot, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        fLine->SetBackgroundColour(pal.hairline);
        footWrap->Add(fLine, 0, wxEXPAND);

        auto* footRow = new wxBoxSizer(wxHORIZONTAL);
        auto* btnOpenCfg = new MacToolbarButton(foot, wxID_ANY, wxString::FromUTF8("打开配置目录"),
                                                MacIconId::OpenFolder, MacButtonVariant::Capsule);
        btnOpenCfg->SetMinHeightDip(30);
        btnOpenCfg->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const wxString dir = PATHS::GetUserSettingsPath();
            if (!dir.IsEmpty())
            {
                wxLaunchDefaultApplication(dir);
                showStatusHint("已打开配置目录");
            }
        });
        footRow->Add(btnOpenCfg, 0, wxALIGN_CENTER_VERTICAL);
        footRow->AddStretchSpacer(1);

        auto* btnCancel = new MacToolbarButton(foot, wxID_CANCEL, wxString::FromUTF8("取消"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        btnCancel->SetMinHeightDip(30);
        btnCancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });

        auto* btnApply = new MacToolbarButton(foot, wxID_OK, wxString::FromUTF8("保存并应用"),
                                              MacIconId::Save, MacButtonVariant::PrimaryAccent);
        btnApply->SetMinHeightDip(30);
        btnApply->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            applyAllSettings();
            EndModal(wxID_OK);
        });

        footRow->Add(btnCancel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        footRow->Add(btnApply, 0, wxALIGN_CENTER_VERTICAL);
        footWrap->Add(footRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
        foot->SetSizer(footWrap);
        root->Add(foot, 0, wxEXPAND);

        SetSizer(root);

        // Select requested initial scope & optional page (constructs ONLY the single active page!)
        int initLocalTab = (aInitialScope == SettingsCenterScope::Common) ? 1 : 0;
        if (!aInitialPage.empty())
        {
            const std::string low = aInitialPage;
            if (aInitialScope == SettingsCenterScope::Common)
            {
                if (low.find("Account") != std::string::npos || low.find("Cloud") != std::string::npos ||
                    low.find("Sync") != std::string::npos)
                {
                    initLocalTab = 0;
                }
                else if (low.find("Mouse") != std::string::npos) initLocalTab = 4;
                else if (low.find("AI") != std::string::npos) initLocalTab = 3;
                else if (low.find("Git") != std::string::npos || low.find("Plugin") != std::string::npos) initLocalTab = 6;
                else if (low.find("Maint") != std::string::npos) initLocalTab = 7;
            }
            else if (aInitialScope == SettingsCenterScope::Schematic)
            {
                if (low.find("Display") != std::string::npos) initLocalTab = 1;
                else if (low.find("Grid") != std::string::npos) initLocalTab = 2;
                else if (low.find("Color") != std::string::npos) initLocalTab = 3;
                else if (low.find("Field") != std::string::npos) initLocalTab = 4;
            }
            else if (aInitialScope == SettingsCenterScope::Pcb)
            {
                if (low.find("Route") != std::string::npos) initLocalTab = 1;
                else if (low.find("Meander") != std::string::npos || low.find("Tuning") != std::string::npos) initLocalTab = 2;
                else if (low.find("Display") != std::string::npos) initLocalTab = 3;
                else if (low.find("Grid") != std::string::npos || low.find("Origin") != std::string::npos) initLocalTab = 4;
                else if (low.find("Color") != std::string::npos) initLocalTab = 5;
                else if (low.find("3D") != std::string::npos) initLocalTab = 6;
            }
        }
        switchScope(aInitialScope, initLocalTab);
        // Header/footer controls are styled once; active page was already themed inside switchScope()
        SyncWindowSubtreeExplorerTheme(this, pal.dark);
        FitAndClampDialogToDisplay(this, wxSize(1080, 700), wxSize(820, 560));
        Layout();
        reflowCurrentPage(true);
        CentreOnParent();
        Thaw();

        Bind(wxEVT_SHOW, [this](wxShowEvent& aEvt) {
            aEvt.Skip();
            if (aEvt.IsShown())
            {
                auto alive = m_alive;
                CallAfter([this, alive]() {
                    if (!alive || !alive->load()) return;
                    reflowCurrentPage(true);
                });
            }
        });
        Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& aEvt) {
            if (aEvt.GetKeyCode() == WXK_ESCAPE)
            {
                EndModal(wxID_CANCEL);
                return;
            }
            aEvt.Skip();
        });

        // Silently pull latest Browser/Web avatar & custom nickname on Settings open
        if (m_host && m_host->IsCloudAccountSignedIn())
        {
            auto alive = m_alive;
            m_host->RefreshCloudAccountProfileAsync([this, alive](bool aOk, const std::string&)
            {
                if (!aOk || !alive || !alive->load()) return;
                if (m_appleAccountCard) m_appleAccountCard->RefreshFromHost();
                if (m_cloudAccountPanel) m_cloudAccountPanel->RefreshFromHost();
            });
        }
    }

    ~LixteenSettingsCenterDialog() override
    {
        if (m_alive) m_alive->store(false);
    }

private:
    void showStatusHint(const char* aUtf8, MacBadgeTone aTone = MacBadgeTone::Success)
    {
        if (m_statusToast)
        {
            m_statusToast->SetBadge(wxString::FromUTF8(aUtf8), aTone, true);
        }
    }

    void ensureScopeBuilt(int aScopeIdx)
    {
        if (aScopeIdx < 0 || aScopeIdx >= 3 || m_scopeBuilt[aScopeIdx]) return;
        m_scopeBuilt[aScopeIdx] = true;
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        if (aScopeIdx == 0)
        {
            buildCommonScope();
        }
        else if (aScopeIdx == 1)
        {
            loadSchematicSnapshot();
            buildSchematicScope();
        }
        else
        {
            loadPcbSnapshot();
            buildPcbScope();
        }
        if (m_sidebarPanels[aScopeIdx])
        {
            LixteenApplyUiFontToWindowTree(m_sidebarPanels[aScopeIdx]);
            SyncWindowSubtreeExplorerTheme(m_sidebarPanels[aScopeIdx], pal.dark);
            m_sidebarPanels[aScopeIdx]->Layout();
        }
    }

    void switchScope(SettingsCenterScope aScope, int aLocalTabIdx)
    {
        Freeze();
        m_scope = aScope;
        const int scopeIdx = static_cast<int>(aScope);
        ensureScopeBuilt(scopeIdx);
        m_scopeSeg->SetSelectedIndex(scopeIdx);
        m_sidebarBook->ChangeSelection(scopeIdx);
        if (aScope == SettingsCenterScope::Common)
            m_headerTitle->SetLabel(wxString::FromUTF8("通用设置"));
        else if (aScope == SettingsCenterScope::Schematic)
            m_headerTitle->SetLabel(wxString::FromUTF8("原理图设置"));
        else
            m_headerTitle->SetLabel(wxString::FromUTF8("PCB 设置"));

        const int targetTab = (aLocalTabIdx >= 0) ? aLocalTabIdx : m_activeLocalTab[scopeIdx];
        selectLocalTab(scopeIdx, targetTab);
        Layout();
        Thaw();
    }

    void selectLocalTab(int aScopeIdx, int aLocalIdx)
    {
        ensureScopeBuilt(aScopeIdx);
        auto& setters   = m_scopeNavSetters[aScopeIdx];
        auto& pages     = m_scopePageIds[aScopeIdx];
        auto& factories = m_scopePageFactories[aScopeIdx];
        if (setters.empty() || pages.empty()) return;
        const int idx = std::clamp(aLocalIdx, 0, static_cast<int>(setters.size()) - 1);
        m_activeLocalTab[aScopeIdx] = idx;
        for (size_t i = 0; i < setters.size(); ++i)
        {
            if (setters[i]) setters[i](static_cast<int>(i) == idx);
        }
        if (pages[static_cast<size_t>(idx)] < 0 &&
            static_cast<size_t>(idx) < factories.size() &&
            factories[static_cast<size_t>(idx)])
        {
            wxWindow* page = factories[static_cast<size_t>(idx)]();
            factories[static_cast<size_t>(idx)] = nullptr;
            if (page)
            {
                const int pageId = static_cast<int>(m_pageBook->GetPageCount());
                m_pageBook->AddPage(page, wxEmptyString);
                pages[static_cast<size_t>(idx)] = pageId;
                const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
                LixteenApplyUiFontToWindowTree(page);
                SyncWindowSubtreeExplorerTheme(page, pal.dark);
                page->Layout();
                if (auto* sc = dynamic_cast<wxScrolledWindow*>(page))
                {
                    sc->FitInside();
                }
            }
        }
        if (pages[static_cast<size_t>(idx)] >= 0)
        {
            m_pageBook->ChangeSelection(pages[static_cast<size_t>(idx)]);
            m_pageBook->Layout();
            reflowCurrentPage(true);
        }
    }

    void reflowCurrentPage(bool aForce)
    {
        if (!m_pageBook) return;
        if (wxWindow* cur = m_pageBook->GetCurrentPage())
        {
            if (auto* rp = dynamic_cast<ResponsiveSettingsScrollPage*>(cur))
            {
                rp->ReflowToViewport(aForce);
            }
        }
    }

    wxPanel* createSidebarPanel(int /*aScopeIdx*/, wxBoxSizer*& aOutSizer)
    {
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        auto* p = new wxPanel(m_sidebarBook, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        p->SetBackgroundColour(pal.subBarBg);
        aOutSizer = new wxBoxSizer(wxVERTICAL);
        aOutSizer->AddSpacer(FromDIP(10));
        p->SetSizer(aOutSizer);
        m_sidebarBook->AddPage(p, wxEmptyString);
        return p;
    }

    void addSidebarGroupLabel(wxPanel* aParent, wxBoxSizer* aSizer, const char* aUtf8, bool aTopGap)
    {
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        if (aTopGap) aSizer->AddSpacer(FromDIP(10));
        auto* lbl = new wxStaticText(aParent, wxID_ANY, wxString::FromUTF8(aUtf8));
        lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.0));
        lbl->SetForegroundColour(pal.textSecondary);
        aSizer->Add(lbl, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));
    }

    void registerTab(int aScopeIdx, wxPanel* aSidebar, wxBoxSizer* aSbSizer,
                     const char* aTitleUtf8, MacIconId aIcon, wxWindow* aPage,
                     const char* aBadgeUtf8 = "")
    {
        const int pageId   = static_cast<int>(m_pageBook->GetPageCount());
        const int localIdx = static_cast<int>(m_scopeNavSetters[aScopeIdx].size());
        m_pageBook->AddPage(aPage, wxEmptyString);
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        LixteenApplyUiFontToWindowTree(aPage);
        SyncWindowSubtreeExplorerTheme(aPage, pal.dark);

        auto* btn = new SettingsNavButton(
            aSidebar, wxString::FromUTF8(aTitleUtf8), aIcon,
            aBadgeUtf8 && *aBadgeUtf8 ? wxString::FromUTF8(aBadgeUtf8) : wxString());
        btn->SetOnClick([this, aScopeIdx, localIdx]() {
            Freeze();
            selectLocalTab(aScopeIdx, localIdx);
            Layout();
            Thaw();
        });
        aSbSizer->Add(btn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
        m_scopeNavSetters[aScopeIdx].push_back([btn](bool aAct) { btn->SetActive(aAct); });
        m_scopePageIds[aScopeIdx].push_back(pageId);
        m_scopePageFactories[aScopeIdx].push_back(nullptr);
    }

    void registerLazyTab(int aScopeIdx, wxPanel* aSidebar, wxBoxSizer* aSbSizer,
                         const char* aTitleUtf8, MacIconId aIcon,
                         std::function<wxWindow*()> aFactory,
                         const char* aBadgeUtf8 = "")
    {
        const int localIdx = static_cast<int>(m_scopeNavSetters[aScopeIdx].size());
        auto* btn = new SettingsNavButton(
            aSidebar, wxString::FromUTF8(aTitleUtf8), aIcon,
            aBadgeUtf8 && *aBadgeUtf8 ? wxString::FromUTF8(aBadgeUtf8) : wxString());
        btn->SetOnClick([this, aScopeIdx, localIdx]() {
            Freeze();
            selectLocalTab(aScopeIdx, localIdx);
            Layout();
            Thaw();
        });
        aSbSizer->Add(btn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
        m_scopeNavSetters[aScopeIdx].push_back([btn](bool aAct) { btn->SetActive(aAct); });
        m_scopePageIds[aScopeIdx].push_back(-1);
        m_scopePageFactories[aScopeIdx].push_back(std::move(aFactory));
    }

    void loadSchematicSnapshot()
    {
        if (m_host && m_host->ManagerFrame() &&
            m_host->ManagerFrame()->Kiway().Player(FRAME_SCH, false))
        {
            std::string req = "LIXTEEN_QUERY_SCH_PREFS";
            m_host->ManagerFrame()->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, req,
                                                        m_host->ManagerFrame());
            const nlohmann::json j = nlohmann::json::parse(req, nullptr, false);
            if (j.is_object() && j.value("ok", false))
            {
                m_schSnap = j;
            }
        }
    }

    void loadPcbSnapshot()
    {
        if (m_host && m_host->ManagerFrame() &&
            m_host->ManagerFrame()->Kiway().Player(FRAME_PCB_EDITOR, false))
        {
            std::string req = "LIXTEEN_QUERY_PCB_PREFS";
            m_host->ManagerFrame()->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, req,
                                                        m_host->ManagerFrame());
            const nlohmann::json j = nlohmann::json::parse(req, nullptr, false);
            if (j.is_object() && j.value("ok", false))
            {
                m_pcbSnap = j;
            }
        }

        // Initialize meander profiles from live board if open, else high-speed defaults
        m_meander[0] = {0.25, 1.00, 0.60, 0.10, 80, true, false};
        m_meander[1] = {0.30, 1.20, 0.80, 0.10, 80, true, false};
        m_meander[2] = {0.15, 0.50, 0.45, 0.05, 90, true, true};
        auto loadM = [&](const char* aKey, MeanderProfileUi& aOut) {
            if (m_pcbSnap.contains(aKey) && m_pcbSnap[aKey].is_object())
            {
                const auto& j = m_pcbSnap[aKey];
                aOut.minA        = j.value("min_a_mm", aOut.minA);
                aOut.maxA        = j.value("max_a_mm", aOut.maxA);
                aOut.spacing     = j.value("spacing_mm", aOut.spacing);
                aOut.step        = j.value("step_mm", aOut.step);
                aOut.radiusPct   = j.value("radius_pct", aOut.radiusPct);
                aOut.rounded     = j.value("rounded", aOut.rounded);
                aOut.singleSided = j.value("single_sided", aOut.singleSided);
            }
        };
        loadM("meander_single", m_meander[0]);
        loadM("meander_diff", m_meander[1]);
        loadM("meander_skew", m_meander[2]);
    }

    // ==================== SCOPE 0: GENERAL SETTINGS (8 LAZY TABS) ====================
    void buildCommonScope()
    {
        const MacThemePalette pal  = GetMacPalette(LixteenGetActiveThemeMode());
        wxPanel*              sb   = m_sidebarPanels[0];
        wxBoxSizer*           sbSz = m_sidebarSizers[0];

        // --- Tab 0.0: macOS Sequoia Apple Account Profile Card pinned at top of sidebar (Lazy Page) ---
        m_appleAccountCard = new AppleAccountSidebarCard(sb, m_host);
        {
            const int localIdx = static_cast<int>(m_scopeNavSetters[0].size());
            m_appleAccountCard->SetOnClick([this, localIdx]()
            {
                Freeze();
                selectLocalTab(0, localIdx);
                Layout();
                Thaw();
            });
            sbSz->Add(m_appleAccountCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
            auto* sbSep = new wxPanel(sb, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
            sbSep->SetBackgroundColour(pal.hairline);
            sbSz->Add(sbSep, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

            m_scopeNavSetters[0].push_back([card = m_appleAccountCard](bool aAct) { card->SetActive(aAct); });
            m_scopePageIds[0].push_back(-1);
            m_scopePageFactories[0].push_back([this]() -> wxWindow*
            {
                m_cloudAccountPanel = new LixteenCloudAccountPanel(
                    m_pageBook, m_host,
                    [this](const char* aMsg, MacBadgeTone aTone) { showStatusHint(aMsg, aTone); },
                    false, nullptr, nullptr, nullptr,
                    [this]()
                    {
                        if (m_appleAccountCard) m_appleAccountCard->RefreshFromHost();
                    },
                    [this]()
                    {
                        m_cloudPulledInDialog = true;
                        showStatusHint("已从云端拉取到本地", MacBadgeTone::Success);
                    });
                return m_cloudAccountPanel;
            });
        }

        addSidebarGroupLabel(sb, sbSz, "工作台偏好", false);

        // --- Tab 0.1: 自动保存与备份 (Lazy) ---
        registerLazyTab(0, sb, sbSz, "自动保存与备份", MacIconId::Save, [this]() -> wxWindow* {
            const MacThemePalette      pal   = GetMacPalette(LixteenGetActiveThemeMode());
            COMMON_SETTINGS*           cfg   = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr;
            const LixteenUiPreferences prefs = m_host ? m_host->GetUiPreferences() : LixteenUiPreferences{};
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("自动保存与工程备份"),
                wxString::FromUTF8("后台静默写入 · 默认原工程位置直接保存，支持自定义独立快照目录"),
                body);

            const auto formatHotReserveBadge = [](int aMode, int aPct, MacBadgeTone& aOutTone) -> wxString {
                const int clampedMode = std::clamp(aMode, 0, 2);
                const int clampedPct  = lixteen::workbench::ClampHotDocFreeRamPercent(aPct);
                if (clampedMode == 1)
                {
                    aOutTone = MacBadgeTone::Accent;
                    return wxString::FromUTF8("全部常驻 · 512 MB 紧急底线");
                }
                if (clampedMode == 2)
                {
                    aOutTone = MacBadgeTone::Neutral;
                    return wxString::FromUTF8("省内存模式 · 仅保留当前项目");
                }
                aOutTone = MacBadgeTone::Success;
                const auto memSnap = lixteen::workbench::QuerySystemPhysicalMemory();
                if (memSnap.valid && memSnap.total_phys_bytes > 0)
                {
                    const std::uint64_t reserveBytes =
                        lixteen::workbench::ComputeElasticFreeReserveBytes(memSnap.total_phys_bytes, clampedPct);
                    const double reserveGb = static_cast<double>(reserveBytes) / (1024.0 * 1024.0 * 1024.0);
                    return wxString::Format(
                        wxString::FromUTF8("%s · 保留 %d%% (约 %.2f GB)"),
                        clampedPct == lixteen::workbench::kDefaultHotDocFreeRamPercent ? "默认弹性" : "自定义弹性",
                        clampedPct,
                        reserveGb);
                }
                return wxString::Format(wxString::FromUTF8("弹性驻留 · 保留 %d%%"), clampedPct);
            };

            const int initHotMode = std::clamp(prefs.hot_doc_retention_mode, 0, 2);
            const int initHotPct  = lixteen::workbench::ClampHotDocFreeRamPercent(prefs.hot_doc_free_ram_percent);
            m_hotRetentionPctValue = initHotPct;
            MacBadgeTone initHotTone = MacBadgeTone::Success;
            const wxString initHotTxt = formatHotReserveBadge(initHotMode, initHotPct, initHotTone);
            m_hotRetentionBadge = new MacStatusBadge(page, initHotTxt, initHotTone, true);

            wxBoxSizer* cMemSz = nullptr;
            auto* cMem = AddSettingsCard(
                page, body, wxString::FromUTF8("多工程文档内存热驻留策略"), cMemSz, m_hotRetentionBadge);
            m_hotRetentionSeg = new MacSegmentedControl(
                cMem, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("按内存自动弹性驻留"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("全部常驻不自动回收"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("省内存模式"), wxEmptyString}});
            m_hotRetentionSeg->SetProportionalSegments(true);
            m_hotRetentionSeg->SetSegmentMetricsDip(116, 27);
            m_hotRetentionSeg->SetAccentHighlight(true);
            m_hotRetentionSeg->SetSelectedIndex(initHotMode);
            AddSettingRow(
                cMem, cMemSz, wxString::FromUTF8("跨项目切换原理图 / 大型 PCB 驻留方式"),
                wxString::FromUTF8("弹性模式不设死板项目数上限：内存充裕时已打开的多层 PCB 与原理图全部常驻秒切，仅在可用内存低于下方安全水位时按 LRU 自动释放最早未活动项目"),
                m_hotRetentionSeg, false);

            auto* hotPctRow = new wxBoxSizer(wxHORIZONTAL);
            m_hotRetentionPctSlider = new wxSlider(
                cMem, wxID_ANY, initHotPct,
                lixteen::workbench::kMinHotDocFreeRamPercent,
                lixteen::workbench::kMaxHotDocFreeRamPercent,
                wxDefaultPosition, wxSize(FromDIP(148), -1), wxSL_HORIZONTAL);
            m_hotRetentionPctSlider->SetBackgroundColour(pal.cardBg);
            m_hotRetentionPctInput = MakeSequoiaNumberInput(
                cMem, wxString::Format(wxS("%d"), initHotPct), 48);
            auto* hotPctUnitLbl = new wxStaticText(cMem, wxID_ANY, wxS("%"));
            hotPctUnitLbl->SetForegroundColour(pal.textSecondary);
            m_hotRetentionResetBtn = new MacToolbarButton(
                cMem, wxID_ANY, wxString::FromUTF8("默认 8%"),
                MacIconId::None, MacButtonVariant::Capsule);
            m_hotRetentionResetBtn->SetMinHeightDip(27);

            hotPctRow->Add(m_hotRetentionPctSlider, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            hotPctRow->Add(m_hotRetentionPctInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
            hotPctRow->Add(hotPctUnitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            hotPctRow->Add(m_hotRetentionResetBtn, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(
                cMem, cMemSz, wxString::FromUTF8("弹性驻留可用内存安全水位阈值（用户自定义）"),
                wxString::FromUTF8("可调范围 2%–50%（默认策略 8%，小内存机型最低保底 768 MB）；调低可常驻更多大型 PCB，调高可为其他软件预留更多余量"),
                hotPctRow, true);

            auto syncHotRetentionUi = [this, cMem, hotPctUnitLbl, formatHotReserveBadge](int aPctValue, bool aSyncText) {
                const int modeIdx = m_hotRetentionSeg ? std::clamp(m_hotRetentionSeg->GetSelectedIndex(), 0, 2) : 0;
                const int clamped = lixteen::workbench::ClampHotDocFreeRamPercent(aPctValue);
                m_hotRetentionPctValue = clamped;
                if (m_hotRetentionPctSlider && m_hotRetentionPctSlider->GetValue() != clamped)
                {
                    m_hotRetentionPctSlider->SetValue(clamped);
                }
                if (aSyncText && m_hotRetentionPctInput)
                {
                    const wxString formatted = wxString::Format(wxS("%d"), clamped);
                    if (m_hotRetentionPctInput->GetValue() != formatted)
                    {
                        m_hotRetentionPctInput->ChangeValue(formatted);
                    }
                }
                const bool isElastic = (modeIdx == 0);
                if (m_hotRetentionPctSlider) m_hotRetentionPctSlider->Enable(isElastic);
                if (m_hotRetentionPctInput)  m_hotRetentionPctInput->Enable(isElastic);
                if (hotPctUnitLbl)           hotPctUnitLbl->Enable(isElastic);
                if (m_hotRetentionResetBtn)
                {
                    m_hotRetentionResetBtn->Enable(
                        isElastic && clamped != lixteen::workbench::kDefaultHotDocFreeRamPercent);
                }
                if (m_hotRetentionBadge)
                {
                    MacBadgeTone tone = MacBadgeTone::Success;
                    const wxString txt = formatHotReserveBadge(modeIdx, clamped, tone);
                    m_hotRetentionBadge->SetBadge(txt, tone, true);
                }
                if (cMem) cMem->Layout();
            };

            m_hotRetentionSeg->SetOnChanged([this, syncHotRetentionUi](int) {
                syncHotRetentionUi(m_hotRetentionPctValue, true);
            });
            m_hotRetentionPctSlider->Bind(wxEVT_SLIDER, [this, syncHotRetentionUi](wxCommandEvent&) {
                if (!m_hotRetentionPctSlider) return;
                syncHotRetentionUi(m_hotRetentionPctSlider->GetValue(), true);
            });
            m_hotRetentionPctInput->Bind(wxEVT_TEXT, [this, syncHotRetentionUi](wxCommandEvent&) {
                if (!m_hotRetentionPctInput) return;
                const std::string rawUtf8(m_hotRetentionPctInput->GetValue().ToUTF8());
                int parsedClamped = m_hotRetentionPctValue;
                if (lixteen::workbench::ParseHotDocFreeRamPercentText(rawUtf8, parsedClamped))
                {
                    m_hotRetentionPctValue = parsedClamped;
                    // Live-sync slider & badge immediately when value is already inside [2..50];
                    // out-of-range intermediate keystrokes (e.g. typing "1" before "5" for "15") update
                    // m_hotRetentionPctValue safely without overwriting the user's cursor text!
                    long rawLong = 0;
                    wxString digitsOnly = m_hotRetentionPctInput->GetValue().Trim(true).Trim(false);
                    digitsOnly.Replace(wxS("%"), wxEmptyString);
                    digitsOnly.Replace(wxString::FromUTF8("％"), wxEmptyString);
                    digitsOnly.Trim(true).Trim(false);
                    if (digitsOnly.ToLong(&rawLong) &&
                        rawLong >= lixteen::workbench::kMinHotDocFreeRamPercent &&
                        rawLong <= lixteen::workbench::kMaxHotDocFreeRamPercent)
                    {
                        syncHotRetentionUi(parsedClamped, false);
                    }
                }
            });
            m_hotRetentionPctInput->Bind(wxEVT_KILL_FOCUS, [this, syncHotRetentionUi](wxFocusEvent& aEvt) {
                aEvt.Skip();
                if (!m_hotRetentionPctInput) return;
                const std::string rawUtf8(m_hotRetentionPctInput->GetValue().ToUTF8());
                int parsedClamped = m_hotRetentionPctValue;
                if (!lixteen::workbench::ParseHotDocFreeRamPercentText(rawUtf8, parsedClamped))
                {
                    parsedClamped = m_hotRetentionPctValue;
                }
                syncHotRetentionUi(parsedClamped, true);
            });
            m_hotRetentionResetBtn->Bind(wxEVT_BUTTON, [syncHotRetentionUi](wxCommandEvent&) {
                syncHotRetentionUi(lixteen::workbench::kDefaultHotDocFreeRamPercent, true);
            });
            syncHotRetentionUi(initHotPct, true);

            wxBoxSizer* c1s = nullptr;
            m_autoSaveBadge = new MacStatusBadge(
                page,
                prefs.auto_save_enabled
                    ? wxString::Format(wxString::FromUTF8("已启用 · 每 %d 分钟"), prefs.auto_save_interval_min)
                    : wxString::FromUTF8("已关闭"),
                prefs.auto_save_enabled ? MacBadgeTone::Success : MacBadgeTone::Neutral, true);
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("定时自动保存（原理图 / PCB）"), c1s, m_autoSaveBadge);

            m_swAutoSave = new SequoiaToggleSwitch(c1, prefs.auto_save_enabled);
            AddSettingRow(c1, c1s, wxString::FromUTF8("启用定时自动保存"),
                          wxString::FromUTF8("仅当原理图或 PCB 存在未保存修改时静默落盘，不打断绘图"),
                          m_swAutoSave, false);

            m_autoSaveIntervalSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("1 分钟"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("3 分钟"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("5 分钟"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("10 分钟"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("15 分钟"), wxEmptyString}});
            m_autoSaveIntervalSeg->SetSegmentMetricsDip(58, 27);
            m_autoSaveIntervalSeg->SetAccentHighlight(true);
            const std::array<int, 5> kMins = {1, 3, 5, 10, 15};
            int initIntIdx = 2;
            for (int i = 0; i < 5; ++i)
                if (prefs.auto_save_interval_min <= kMins[static_cast<size_t>(i)]) { initIntIdx = i; break; }
            m_autoSaveIntervalSeg->SetSelectedIndex(initIntIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("自动保存时间间隔"),
                          wxString::FromUTF8("推荐 5 分钟，兼顾数据安全与大型板卡保存流畅度"),
                          m_autoSaveIntervalSeg);

            m_swAutoSaveDeact = new SequoiaToggleSwitch(c1, prefs.auto_save_on_deactivate);
            AddSettingRow(c1, c1s, wxString::FromUTF8("切换离开软件窗口时自动保存"),
                          wxString::FromUTF8("切去查芯片手册或浏览资料时自动保存，防断电丢图"),
                          m_swAutoSaveDeact);

            m_autoSaveLocSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("原工程位置（直接保存）"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("自定义目录"), wxEmptyString}});
            m_autoSaveLocSeg->SetSegmentMetricsDip(96, 27);
            m_autoSaveLocSeg->SetAccentHighlight(true);
            m_autoSaveLocSeg->SetSelectedIndex(prefs.auto_save_use_custom_dir ? 1 : 0);
            AddSettingRow(c1, c1s, wxString::FromUTF8("自动保存文件存放位置"),
                          wxString::FromUTF8("默认原地直接保存；选择自定义目录则按 <目录>\\<工程名>\\ 归类快照"),
                          m_autoSaveLocSeg);

            // Custom Auto-Save Dir row (shown cleanly when 自定义目录 is selected)
            m_customDirPanel = new wxPanel(c1, wxID_ANY);
            m_customDirPanel->SetBackgroundColour(pal.cardBg);
            auto* cdpWrap = new wxBoxSizer(wxVERTICAL);
            auto* dirCtrlRow = new wxBoxSizer(wxHORIZONTAL);
            wxString defaultSnapDir = wxString::FromUTF8(prefs.auto_save_custom_dir);
            if (defaultSnapDir.IsEmpty())
            {
                defaultSnapDir = PATHS::GetUserSettingsPath() + wxFILE_SEP_PATH + wxS("AutoSave");
            }
            m_autoSaveDirInput = MakeSequoiaTextInput(m_customDirPanel, defaultSnapDir,
                                                      wxString::FromUTF8("选择自动保存目录..."), 210);
            auto* btnBrowseDir = new MacToolbarButton(m_customDirPanel, wxID_ANY, wxString::FromUTF8("浏览..."),
                                                      MacIconId::None, MacButtonVariant::Capsule);
            btnBrowseDir->SetMinHeightDip(27);
            btnBrowseDir->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                wxDirDialog dd(this, wxString::FromUTF8("选择自动保存快照目录"), m_autoSaveDirInput->GetValue());
                if (dd.ShowModal() == wxID_OK)
                {
                    m_autoSaveDirInput->SetValue(dd.GetPath());
                }
            });
            auto* btnOpenDir = new MacToolbarButton(m_customDirPanel, wxID_ANY, wxString::FromUTF8("打开"),
                                                    MacIconId::None, MacButtonVariant::Capsule);
            btnOpenDir->SetMinHeightDip(27);
            btnOpenDir->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                const wxString d = m_autoSaveDirInput->GetValue().Trim(true).Trim(false);
                if (!d.IsEmpty())
                {
                    std::error_code ec;
                    std::filesystem::create_directories(std::filesystem::path(d.wc_str()), ec);
                    wxLaunchDefaultApplication(d);
                }
            });
            m_autoSaveKeepInput = MakeSequoiaNumberInput(m_customDirPanel,
                                                         wxString::Format(wxS("%d"), prefs.auto_save_keep_count), 46);
            auto* keepLbl = new wxStaticText(m_customDirPanel, wxID_ANY, wxString::FromUTF8("份"));
            keepLbl->SetForegroundColour(pal.textSecondary);
            dirCtrlRow->Add(m_autoSaveDirInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            dirCtrlRow->Add(btnBrowseDir, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            dirCtrlRow->Add(btnOpenDir, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            dirCtrlRow->Add(m_autoSaveKeepInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
            dirCtrlRow->Add(keepLbl, 0, wxALIGN_CENTER_VERTICAL);

            AddSettingRowWithSizer(m_customDirPanel, cdpWrap, wxString::FromUTF8("自定义快照目录与保留份数"),
                                   wxString::FromUTF8("不覆盖原工程文件，超出保留份数自动滚动清理最旧快照"),
                                   dirCtrlRow, true);
            m_customDirPanel->SetSizer(cdpWrap);
            m_customDirPanel->Show(prefs.auto_save_use_custom_dir);
            c1s->Add(m_customDirPanel, 0, wxEXPAND);

            auto syncAutoSaveUi = [this, page]() {
                const bool on = m_swAutoSave->GetValue();
                static constexpr int kMap[5] = {1, 3, 5, 10, 15};
                const int mins = kMap[std::clamp(m_autoSaveIntervalSeg->GetSelectedIndex(), 0, 4)];
                m_autoSaveBadge->SetBadge(
                    on ? wxString::Format(wxString::FromUTF8("已启用 · 每 %d 分钟"), mins)
                       : wxString::FromUTF8("已关闭"),
                    on ? MacBadgeTone::Success : MacBadgeTone::Neutral, true);
                m_customDirPanel->Show(m_autoSaveLocSeg->GetSelectedIndex() == 1);
                page->Layout();
                page->FitInside();
            };
            m_swAutoSave->SetOnChanged([syncAutoSaveUi](bool) { syncAutoSaveUi(); });
            m_autoSaveIntervalSeg->SetOnChanged([syncAutoSaveUi](int) { syncAutoSaveUi(); });
            m_autoSaveLocSeg->SetOnChanged([syncAutoSaveUi](int) { syncAutoSaveUi(); });

            // Card 2: Project History Backup (COMMON_SETTINGS::m_Backup)
            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("工程历史备份归档（防误操作回滚）"), c2s);
            m_swBackupEnable = new SequoiaToggleSwitch(c2, cfg ? cfg->m_Backup.enabled : true);
            AddSettingRow(c2, c2s, wxString::FromUTF8("保存时自动创建工程历史备份"),
                          wxString::FromUTF8("在工程保存节点自动留存历史快照，支持随时一键回滚"),
                          m_swBackupEnable, false);

            m_backupFmtSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("增量备份"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("ZIP 压缩包"), wxEmptyString}});
            m_backupFmtSeg->SetSegmentMetricsDip(80, 27);
            m_backupFmtSeg->SetAccentHighlight(true);
            m_backupFmtSeg->SetSelectedIndex((cfg && cfg->m_Backup.format == BACKUP_FORMAT::ZIP) ? 1 : 0);
            AddSettingRow(c2, c2s, wxString::FromUTF8("备份归档格式"),
                          wxString::FromUTF8("增量备份体积小速度快；ZIP 压缩包独立易拷贝"),
                          m_backupFmtSeg);

            m_backupLocSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("工程目录"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("软件用户目录"), wxEmptyString}});
            m_backupLocSeg->SetSegmentMetricsDip(86, 27);
            m_backupLocSeg->SetAccentHighlight(true);
            m_backupLocSeg->SetSelectedIndex((cfg && cfg->m_Backup.location == BACKUP_LOCATION::USER_DIR) ? 1 : 0);
            AddSettingRow(c2, c2s, wxString::FromUTF8("备份存放位置"),
                          wxString::FromUTF8("默认保存在工程目录 backups/ 下"), m_backupLocSeg);

            const unsigned long long mbVal = cfg ? (cfg->m_Backup.limit_total_size / (1024ULL * 1024ULL)) : 100ULL;
            auto* mbRow = new wxBoxSizer(wxHORIZONTAL);
            m_backupMaxMbInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%llu"), mbVal), 68);
            auto* mbLbl = new wxStaticText(c2, wxID_ANY, wxS("MB"));
            mbLbl->SetForegroundColour(pal.textSecondary);
            mbRow->Add(m_backupMaxMbInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            mbRow->Add(mbLbl, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("单个工程最大备份总容量"),
                                   wxString::FromUTF8("超过上限自动清理最旧快照（0 表示不限）"), mbRow);

            page->FitInside();
            return page;
        }, "新增");

        // --- Tab 0.2: 外观、语言与字体 (Lazy) ---
        registerLazyTab(0, sb, sbSz, "外观、语言与字体", MacIconId::Appearance, [this]() -> wxWindow* {
            const MacThemePalette      pal   = GetMacPalette(LixteenGetActiveThemeMode());
            COMMON_SETTINGS*           cfg   = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr;
            const LixteenUiPreferences prefs = m_host ? m_host->GetUiPreferences() : LixteenUiPreferences{};
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("外观、语言与字体"),
                wxString::FromUTF8("界面语言、软件与图纸字体、主题配色、渲染引擎与显示器 PPI 校准"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("语言与字体设置"), c1s);

            m_langSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("简体中文"), wxEmptyString},
                 {MacIconId::None, wxS("English"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("繁體中文"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("跟随系统"), wxEmptyString}});
            m_langSeg->SetSegmentMetricsDip(68, 27);
            m_langSeg->SetAccentHighlight(true);
            int langIdx = 0;
            if (prefs.ui_language == "en_GB") langIdx = 1;
            else if (prefs.ui_language == "zh_TW") langIdx = 2;
            else if (prefs.ui_language == "system") langIdx = 3;
            m_langSeg->SetSelectedIndex(langIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("界面显示语言"),
                          wxString::FromUTF8("切换菜单、属性栏与弹窗语言（切换后建议重启生效）"),
                          m_langSeg, false);

            // UI Font + Scale
            auto* uiFontRow = new wxBoxSizer(wxHORIZONTAL);
            m_uiFontSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("资源圆体"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("更纱黑体"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("微软雅黑 UI"), wxEmptyString}});
            m_uiFontSeg->SetSegmentMetricsDip(72, 27);
            m_uiFontSeg->SetAccentHighlight(true);
            int uiFontIdx = 0;
            if (prefs.ui_font_family.find("Sarasa") != std::string::npos) uiFontIdx = 1;
            else if (prefs.ui_font_family.find("YaHei") != std::string::npos) uiFontIdx = 2;
            m_uiFontSeg->SetSelectedIndex(uiFontIdx);

            m_uiScaleSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxS("90%"), wxEmptyString},
                 {MacIconId::None, wxS("100%"), wxEmptyString},
                 {MacIconId::None, wxS("110%"), wxEmptyString},
                 {MacIconId::None, wxS("120%"), wxEmptyString}});
            m_uiScaleSeg->SetSegmentMetricsDip(46, 27);
            m_uiScaleSeg->SetAccentHighlight(true);
            int scIdx = 1;
            if (prefs.ui_font_pt <= 10.6) scIdx = 0;
            else if (prefs.ui_font_pt >= 13.0) scIdx = 3;
            else if (prefs.ui_font_pt >= 12.1) scIdx = 2;
            m_uiScaleSeg->SetSelectedIndex(scIdx);
            uiFontRow->Add(m_uiFontSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            uiFontRow->Add(m_uiScaleSeg, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("软件界面字体与字号缩放"),
                                   wxString::FromUTF8("统一控制顶部栏、侧栏、属性面板与弹窗文字清晰度"), uiFontRow);

            m_canvasFontSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxS("Times New Roman"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("更纱黑体"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("资源圆体"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("微软雅黑"), wxEmptyString},
                 {MacIconId::None, wxS("Arial"), wxEmptyString}});
            m_canvasFontSeg->SetSegmentMetricsDip(58, 27);
            m_canvasFontSeg->SetAccentHighlight(true);
            int cfIdx = 0;
            if (prefs.canvas_font == "Sarasa UI SC") cfIdx = 1;
            else if (prefs.canvas_font == "Resource Han Rounded CN") cfIdx = 2;
            else if (prefs.canvas_font.find("YaHei") != std::string::npos) cfIdx = 3;
            else if (prefs.canvas_font == "Arial") cfIdx = 4;
            else if (prefs.canvas_font != "Times New Roman") cfIdx = -1;
            if (cfIdx >= 0) m_canvasFontSeg->SetSelectedIndex(cfIdx);
            else m_canvasFontSeg->ClearSelection();
            AddSettingRow(c1, c1s, wxString::FromUTF8("原理图与图纸默认字体"),
                          wxString::FromUTF8("默认 Times New Roman；原理图与非丝印标注缺字自动使用下方中文回退字体"),
                          m_canvasFontSeg);

            const std::string silkFontPref = LoadPersistedPcbSilkFont();
            m_pcbSilkFontSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("圆润等线矢量"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("资源圆体"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("更纱黑体"), wxEmptyString},
                 {MacIconId::None, wxS("Arial"), wxEmptyString}});
            m_pcbSilkFontSeg->SetSegmentMetricsDip(68, 27);
            m_pcbSilkFontSeg->SetAccentHighlight(true);
            int sfIdx = 0;
            if (silkFontPref == "Resource Han Rounded CN") sfIdx = 1;
            else if (silkFontPref == "Sarasa UI SC") sfIdx = 2;
            else if (silkFontPref == "Arial") sfIdx = 3;
            m_pcbSilkFontSeg->SetSelectedIndex(sfIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("PCB 丝印层默认字体"),
                          wxString::FromUTF8("F.SilkS / B.SilkS 位号与丝印文本独立默认字体，消除 0402/0603 细衬线字宽 DRC 告警"),
                          m_pcbSilkFontSeg);

            m_cjkFallbackSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxS("Sarasa UI SC"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("资源圆体"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("微软雅黑"), wxEmptyString}});
            m_cjkFallbackSeg->SetSegmentMetricsDip(78, 27);
            m_cjkFallbackSeg->SetAccentHighlight(true);
            int fbIdx = 0;
            if (prefs.cjk_fallback_font == "Resource Han Rounded CN") fbIdx = 1;
            else if (prefs.cjk_fallback_font.find("YaHei") != std::string::npos) fbIdx = 2;
            m_cjkFallbackSeg->SetSelectedIndex(fbIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("中文回退字体"),
                          wxString::FromUTF8("西文字体（如 Times New Roman）渲染中文与导出 PDF 时的矢量回退字体"),
                          m_cjkFallbackSeg);

            // Card 2: Theme, Icon size, PPI & Renderer
            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("主题、清晰度与图形渲染引擎"), c2s);

            m_themeSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("浅色"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("深色"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("护眼浅绿"), wxEmptyString}});
            m_themeSeg->SetSegmentMetricsDip(72, 27);
            m_themeSeg->SetAccentHighlight(true);
            const LIXTEEN_THEME_MODE curTm = LixteenGetActiveThemeMode();
            m_themeSeg->SetSelectedIndex(curTm == LIXTEEN_THEME_MODE::DARK ? 1
                                        : (curTm == LIXTEEN_THEME_MODE::EYECARE ? 2 : 0));
            m_themeSeg->SetOnChanged([this](int aIdx) {
                const int clampedIdx = std::clamp(aIdx, 0, 2);
                const char* mappedTheme =
                    (clampedIdx == 1) ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_DARK
                                      : (clampedIdx == 2 ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_EYECARE
                                                         : COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT);
                m_schSnap["color_theme"] = std::string(mappedTheme);
                m_pcbSnap["color_theme"] = std::string(mappedTheme);
                if (m_schColorSeg)
                    m_schColorSeg->SetSelectedIndex(clampedIdx);
                if (m_pcbColorSeg)
                    m_pcbColorSeg->SetSelectedIndex(clampedIdx);
            });
            AddSettingRow(c2, c2s, wxString::FromUTF8("工作台界面主题"),
                          wxString::FromUTF8("统一应用于顶部工具栏、侧边停靠栏、弹窗、原理图与 PCB 画布配色"),
                          m_themeSeg, false);

            auto* iconPpiRow = new wxBoxSizer(wxHORIZONTAL);
            m_iconSizeSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("紧凑"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("标准"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("大号"), wxEmptyString}});
            m_iconSizeSeg->SetSegmentMetricsDip(52, 27);
            m_iconSizeSeg->SetAccentHighlight(true);
            int icoSzIdx = 1;
            if (cfg)
            {
                if (cfg->m_Appearance.toolbar_icon_size <= 18) icoSzIdx = 0;
                else if (cfg->m_Appearance.toolbar_icon_size >= 30) icoSzIdx = 2;
            }
            m_iconSizeSeg->SetSelectedIndex(icoSzIdx);

            const int ppiVal = (cfg && cfg->m_Appearance.zoom_correction_factor > 0.1)
                                   ? static_cast<int>(std::lround(cfg->m_Appearance.zoom_correction_factor * 96.0))
                                   : 96;
            m_ppiInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%d"), ppiVal), 54);
            auto* ppiLbl = new wxStaticText(c2, wxID_ANY, wxS("PPI"));
            ppiLbl->SetForegroundColour(pal.textSecondary);
            auto* btnDetectPpi = new MacToolbarButton(c2, wxID_ANY, wxString::FromUTF8("检测"),
                                                      MacIconId::None, MacButtonVariant::Capsule);
            btnDetectPpi->SetMinHeightDip(27);
            btnDetectPpi->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                const wxSize dpi = GetDPI();
                m_ppiInput->SetValue(wxString::Format(wxS("%d"), std::max(72, dpi.x)));
                showStatusHint("已自动检测显示器物理 PPI");
            });
            iconPpiRow->Add(m_iconSizeSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            iconPpiRow->Add(m_ppiInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            iconPpiRow->Add(ppiLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            iconPpiRow->Add(btnDetectPpi, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("工具栏图标尺寸 / 显示器 PPI 校准"),
                                   wxString::FromUTF8("PPI 用于校准画布 1:1 物理尺寸显示"), iconPpiRow);

            auto* gfxRow = new wxBoxSizer(wxHORIZONTAL);
            const LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE curGfx = LixteenGetEffectiveGraphicsProfile();
            m_initCanvasType = (curGfx.canvasType == EDA_DRAW_PANEL_GAL::GAL_TYPE_CAIRO)
                                   ? EDA_DRAW_PANEL_GAL::GAL_TYPE_CAIRO
                                   : EDA_DRAW_PANEL_GAL::GAL_TYPE_OPENGL;
            m_initAaMode     = std::clamp(curGfx.aa2dMode, 0, 2);

            m_rendererSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("硬件加速"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("软件兼容"), wxEmptyString}});
            m_rendererSeg->SetSegmentMetricsDip(72, 27);
            m_rendererSeg->SetAccentHighlight(true);
            m_rendererSeg->SetSelectedIndex(
                (m_initCanvasType == EDA_DRAW_PANEL_GAL::GAL_TYPE_CAIRO) ? 1 : 0);

            m_aaSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("关闭"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("快速"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("高品质"), wxEmptyString}});
            m_aaSeg->SetSegmentMetricsDip(54, 27);
            m_aaSeg->SetAccentHighlight(true);
            m_aaSeg->SetSelectedIndex(m_initAaMode);
            gfxRow->Add(m_rendererSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            gfxRow->Add(m_aaSeg, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("画布渲染引擎与抗锯齿"),
                                   wxString::FromUTF8("集成显卡建议开启硬件加速，驱动异常时可选软件兼容"), gfxRow);

            auto* dimRow = new wxBoxSizer(wxHORIZONTAL);
            const int dimPct = cfg ? static_cast<int>(std::lround(cfg->m_Appearance.hicontrast_dimming_factor * 100.0)) : 80;
            m_dimInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%d"), std::clamp(dimPct, 20, 95)), 56);
            auto* pctLbl = new wxStaticText(c2, wxID_ANY, wxS("%"));
            pctLbl->SetForegroundColour(pal.textSecondary);
            dimRow->Add(m_dimInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            dimRow->Add(pctLbl, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("高对比度模式背景暗化程度"),
                                   wxString::FromUTF8("单层或网络高亮时非激活对象的暗化比例"), dimRow);

            m_swMenuIcons   = new SequoiaToggleSwitch(c2, cfg ? cfg->m_Appearance.use_icons_in_menus : true);
            m_swScrollbars  = new SequoiaToggleSwitch(c2, cfg ? cfg->m_Appearance.show_scrollbars : false);
            m_swGridStripe  = new SequoiaToggleSwitch(c2, cfg ? cfg->m_Appearance.grid_striping : false);
            m_swSysCursor   = new SequoiaToggleSwitch(c2, cfg ? !cfg->m_Appearance.use_custom_cursors : false);
            auto* uiDetailRow = new wxBoxSizer(wxHORIZONTAL);
            auto addMiniToggle = [&](const char* aLbl, SequoiaToggleSwitch* aSw) {
                auto* t = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(aLbl));
                t->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
                t->SetForegroundColour(pal.textSecondary);
                uiDetailRow->Add(t, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                uiDetailRow->Add(aSw, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
            };
            addMiniToggle("菜单图标", m_swMenuIcons);
            addMiniToggle("滚动条", m_swScrollbars);
            addMiniToggle("斑马纹", m_swGridStripe);
            addMiniToggle("系统光标", m_swSysCursor);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("界面细节开关"), wxEmptyString, uiDetailRow);

            page->FitInside();
            return page;
        });

        // --- Tab 0.3: AI 助手与模型 (Lazy) ---
        registerLazyTab(0, sb, sbSz, "AI 助手与模型", MacIconId::AiSparkles, [this]() -> wxWindow* {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("AI 助手与模型设置"),
#ifdef __WXMSW__
                wxString::FromUTF8("模型接口、Windows 凭据管理器加密密钥与工程上下文安全边界"),
#elif defined(__WXOSX__)
                wxString::FromUTF8("模型接口、macOS 钥匙串加密密钥与工程上下文安全边界"),
#else
                wxString::FromUTF8("模型接口、本机安全凭据库加密密钥与工程上下文安全边界"),
#endif
                body);

            const lixteen::ai::AiEndpointConfig aiCfg =
                m_host ? m_host->LoadAiEndpointConfig() : lixteen::ai::AiEndpointConfig{};

            wxBoxSizer* c1s = nullptr;
            auto* aiBadge = new MacStatusBadge(
                page,
#ifdef __WXMSW__
                wxString::FromUTF8("Win32 加密凭据保护"),
#elif defined(__WXOSX__)
                wxString::FromUTF8("macOS 钥匙串加密保护"),
#else
                wxString::FromUTF8("系统安全凭据保护"),
#endif
                MacBadgeTone::Success, true);
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("模型服务与 API 接口"), c1s, aiBadge);

            m_aiProviderSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxS("Gemini"), wxEmptyString},
                 {MacIconId::None, wxS("DeepSeek"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("OpenAI 兼容"), wxEmptyString},
                 {MacIconId::None, wxS("Claude"), wxEmptyString}});
            m_aiProviderSeg->SetSegmentMetricsDip(74, 27);
            m_aiProviderSeg->SetAccentHighlight(true);
            int pIdx = 0;
            if (aiCfg.provider == lixteen::ai::AiProviderKind::DeepSeek) pIdx = 1;
            else if (aiCfg.provider == lixteen::ai::AiProviderKind::OpenAiCompatible) pIdx = 2;
            else if (aiCfg.provider == lixteen::ai::AiProviderKind::AnthropicClaude) pIdx = 3;
            m_aiProviderSeg->SetSelectedIndex(pIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("AI 模型服务商预设"),
                          wxString::FromUTF8("切换服务商自动填充标准 API 接口与推荐模型"),
                          m_aiProviderSeg, false);

            auto* urlRow = new wxBoxSizer(wxHORIZONTAL);
            m_aiBaseUrlInput = MakeSequoiaTextInput(c1, wxString::FromUTF8(aiCfg.base_url),
                                                    wxS("https://api.deepseek.com/v1"), 220);
            m_aiModelInput   = MakeSequoiaTextInput(c1, wxString::FromUTF8(aiCfg.model),
                                                    wxS("deepseek-chat"), 135);
            urlRow->Add(m_aiBaseUrlInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            urlRow->Add(m_aiModelInput, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("接口地址 (Base URL) 与默认模型"),
                                   wxString::FromUTF8("支持兼容 OpenAI 格式的自建或本地 Ollama 服务"), urlRow);

            m_aiProviderSeg->SetOnChanged([this](int aIdx) {
                if (aIdx == 0)
                {
                    m_aiBaseUrlInput->SetValue(wxS("https://generativelanguage.googleapis.com"));
                    m_aiModelInput->SetValue(wxS("gemini-2.5-pro"));
                }
                else if (aIdx == 1)
                {
                    m_aiBaseUrlInput->SetValue(wxS("https://api.deepseek.com/v1"));
                    m_aiModelInput->SetValue(wxS("deepseek-chat"));
                }
                else if (aIdx == 2)
                {
                    m_aiBaseUrlInput->SetValue(wxS("https://api.openai.com/v1"));
                    m_aiModelInput->SetValue(wxS("gpt-4o"));
                }
                else if (aIdx == 3)
                {
                    m_aiBaseUrlInput->SetValue(wxS("https://api.anthropic.com"));
                    m_aiModelInput->SetValue(wxS("claude-3-7-sonnet-latest"));
                }
            });

            auto* keyRow = new wxBoxSizer(wxHORIZONTAL);
            auto* btnKeys = new MacToolbarButton(c1, wxID_ANY, wxString::FromUTF8("配置 / 更换加密密钥..."),
                                                 MacIconId::CommandKey, MacButtonVariant::Capsule);
            btnKeys->SetMinHeightDip(28);
            btnKeys->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_host) m_host->OpenAiSettingsDialog(1);
            });
            auto* btnFullAi = new MacToolbarButton(c1, wxID_ANY, wxString::FromUTF8("高级模型与订阅设置..."),
                                                   MacIconId::AiSparkles, MacButtonVariant::Capsule);
            btnFullAi->SetMinHeightDip(28);
            btnFullAi->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_host) m_host->OpenAiSettingsDialog(0);
            });
            keyRow->Add(btnKeys, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            keyRow->Add(btnFullAi, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("API Key 安全凭据管理"),
#ifdef __WXMSW__
                                   wxString::FromUTF8("仅通过系统凭据管理器 (Win32 CredWrite) 加密存储，绝不写明文"), keyRow);
#elif defined(__WXOSX__)
                                   wxString::FromUTF8("仅通过 macOS 钥匙串 (Keychain) 加密存储，绝不写明文"), keyRow);
#else
                                   wxString::FromUTF8("仅通过本机受保护凭据库安全存储，绝不写明文"), keyRow);
#endif

            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("AI 协作行为与安全边界"), c2s);
            m_swAiAutoRoute  = new SequoiaToggleSwitch(c2, aiCfg.auto_route_by_complexity);
            AddSettingRow(c2, c2s, wxString::FromUTF8("按任务复杂度自动路由模型"),
                          wxString::FromUTF8("简单查询走快速轻量模型，复杂审图自动切换强推理模型"),
                          m_swAiAutoRoute, false);

            m_swAiAutonomous = new SequoiaToggleSwitch(c2, aiCfg.autonomous_mode);
            AddSettingRow(c2, c2s, wxString::FromUTF8("允许 AI 连续执行多步审图与辅助修改（支持 Ctrl+Z 原子撤销）"),
                          wxString::FromUTF8("每次修改均打包为独立撤销步，安全可回退"),
                          m_swAiAutonomous);

            m_swAiExtMcp = new SequoiaToggleSwitch(c2, aiCfg.enable_external_mcp);
            AddSettingRow(c2, c2s, wxString::FromUTF8("启用外部 MCP 工具与联网芯片手册检索"),
                          wxString::FromUTF8("自动核对官方 Datasheet 引脚定义、封装尺寸与外围推荐电路"),
                          m_swAiExtMcp);

            page->FitInside();
            return page;
        }, "整合");

        // --- Tab 0.4: 鼠标、滚轮与交互 (Lazy) ---
        registerLazyTab(0, sb, sbSz, "鼠标、滚轮与交互", MacIconId::CursorSelect, [this]() -> wxWindow* {
            const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
            COMMON_SETTINGS*      cfg = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr;
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("鼠标、滚轮与交互"),
                wxString::FromUTF8("滚轮缩放习惯、鼠标拖拽绑定、编辑行为与栅格快捷键"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("滚轮与鼠标拖拽绑定"), c1s);

            const bool isErgonomic = cfg ? (cfg->m_Input.scroll_modifier_zoom == WXK_CONTROL) : true;
            m_wheelModeSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("推荐：滚轮上下 · Ctrl 缩放"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("滚轮直接缩放"), wxEmptyString}});
            m_wheelModeSeg->SetSegmentMetricsDip(116, 27);
            m_wheelModeSeg->SetAccentHighlight(true);
            m_wheelModeSeg->SetSelectedIndex(isErgonomic ? 0 : 1);
            AddSettingRow(c1, c1s, wxString::FromUTF8("画布滚轮操作方案"),
                          wxString::FromUTF8("原理图、PCB 与 3D 视图同步生效；Shift+滚轮水平平移"),
                          m_wheelModeSeg, false);

            m_leftDragSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("框选"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("拖已选"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("直接拖拽"), wxEmptyString}});
            m_leftDragSeg->SetSegmentMetricsDip(62, 27);
            m_leftDragSeg->SetAccentHighlight(true);
            int ldIdx = 2;
            if (cfg)
            {
                if (cfg->m_Input.drag_left == MOUSE_DRAG_ACTION::SELECT) ldIdx = 0;
                else if (cfg->m_Input.drag_left == MOUSE_DRAG_ACTION::DRAG_SELECTED) ldIdx = 1;
            }
            m_leftDragSeg->SetSelectedIndex(ldIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("鼠标左键按住拖拽动作"),
                          wxString::FromUTF8("推荐「直接拖拽」，点击器件即可流畅移动"), m_leftDragSeg);

            m_rightDragSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("平移画布"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("缩放"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("无"), wxEmptyString}});
            m_rightDragSeg->SetSegmentMetricsDip(64, 27);
            m_rightDragSeg->SetAccentHighlight(true);
            int rdIdx = 0;
            if (cfg)
            {
                if (cfg->m_Input.drag_right == MOUSE_DRAG_ACTION::ZOOM) rdIdx = 1;
                else if (cfg->m_Input.drag_right == MOUSE_DRAG_ACTION::NONE) rdIdx = 2;
            }
            m_rightDragSeg->SetSelectedIndex(rdIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("鼠标右键按住拖拽动作"),
                          wxString::FromUTF8("右键按住平移画布，单击仍弹出上下文菜单"), m_rightDragSeg);

            m_swZoomCenter = new SequoiaToggleSwitch(c1, cfg ? cfg->m_Input.center_on_zoom : false);
            m_swAutoPan    = new SequoiaToggleSwitch(c1, cfg ? cfg->m_Input.auto_pan : true);
            m_swZoomAccel  = new SequoiaToggleSwitch(c1, cfg ? cfg->m_Input.zoom_acceleration : true);
            m_swHorizPan   = new SequoiaToggleSwitch(c1, cfg ? cfg->m_Input.horizontal_pan : true);
            auto* mouseOptRow = new wxBoxSizer(wxHORIZONTAL);
            auto addMT = [&](const char* aL, SequoiaToggleSwitch* aSw) {
                auto* t = new wxStaticText(c1, wxID_ANY, wxString::FromUTF8(aL));
                t->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
                t->SetForegroundColour(pal.textSecondary);
                mouseOptRow->Add(t, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                mouseOptRow->Add(aSw, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            };
            addMT("加速", m_swZoomAccel);
            addMT("边缘平移", m_swAutoPan);
            addMT("居中缩放", m_swZoomCenter);
            addMT("水平滚轮", m_swHorizPan);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("缩放与平移手感"), wxEmptyString, mouseOptRow);

            // Card 2: Grid Hotkeys & Editing Behavior
            wxBoxSizer* c2s = nullptr;
            auto* btnHk = new MacToolbarButton(page, wxID_ANY, wxString::FromUTF8("在快捷键中心自定义 →"),
                                               MacIconId::None, MacButtonVariant::Capsule);
            btnHk->SetMinHeightDip(24);
            btnHk->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_host)
                {
                    LIXTEEN_HOTKEYS_DIALOG hkDlg(this, m_host);
                    hkDlg.ShowModal();
                }
            });
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("栅格快捷键与编辑行为"), c2s, btnHk);

            AddSettingRow(c2, c2s, wxString::FromUTF8("快捷循环切换常用栅格"),
                          wxString::FromUTF8("原理图与 PCB 统一生效，按一次循环切换步进并在底栏同步"),
                          new SequoiaKeycapRow(c2, {wxS("G")}), false);
            AddSettingRow(c2, c2s, wxString::FromUTF8("快捷打开栅格属性与自定义"),
                          wxString::FromUTF8("呼出轻量浮窗开关栅格显隐、样式或设置自定义 X/Y 间距"),
                          new SequoiaKeycapRow(c2, {wxS("Shift"), wxS("G")}));

            m_swWarpMouse  = new SequoiaToggleSwitch(c2, cfg ? cfg->m_Input.warp_mouse_on_move : false);
            AddSettingRow(c2, c2s, wxString::FromUTF8("移动对象时自动将鼠标吸附到锚点"),
                          wxString::FromUTF8("关闭后按鼠标当前位置相对拖拽（推荐）"), m_swWarpMouse);

            const auto initSnap = LixteenGetSnapConfig();
            m_swFullTextBoxPick = new SequoiaToggleSwitch(c2, initSnap.full_text_box_pick);
            AddSettingRow(c2, c2s, wxString::FromUTF8("文字全框任意字母抓取"),
                          wxString::FromUTF8("点击原理图/PCB 字符串任意字母（含首尾与镂空区）即可选中，无需找中心"),
                          m_swFullTextBoxPick);

            auto* btnOpenSnap = new MacToolbarButton(c2, wxID_ANY, wxString::FromUTF8("配置对象抓取点..."),
                                                     MacIconId::None, MacButtonVariant::Capsule);
            btnOpenSnap->SetMinHeightDip(26);
            btnOpenSnap->Bind(wxEVT_BUTTON, [this, btnOpenSnap](wxCommandEvent&)
            {
                if (m_host)
                {
                    m_host->ShowEditorSnapPopover(FRAME_PCB_EDITOR, btnOpenSnap, wxPoint(0, 0));
                    if (m_swFullTextBoxPick)
                        m_swFullTextBoxPick->SetValue(LixteenGetSnapConfig().full_text_box_pick, false);
                }
            });
            AddSettingRow(c2, c2s, wxString::FromUTF8("对象抓取点（孔/焊盘/器件/字符/端点）"),
                          wxString::FromUTF8("也可在原理图与 PCB 底栏右侧「抓取点」按钮一键展开实时调整"),
                          btnOpenSnap);

            m_swSelectFirst  = new SequoiaToggleSwitch(c2, cfg ? !cfg->m_Input.immediate_actions : true);
            m_swHotkeyToast  = new SequoiaToggleSwitch(c2, cfg ? cfg->m_Input.hotkey_feedback : true);
            m_swFocusFollow  = new SequoiaToggleSwitch(c2, cfg ? cfg->m_Input.focus_follow_sch_pcb : false);
            auto* editOptRow = new wxBoxSizer(wxHORIZONTAL);
            auto addET = [&](const char* aL, SequoiaToggleSwitch* aSw) {
                auto* t = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(aL));
                t->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
                t->SetForegroundColour(pal.textSecondary);
                editOptRow->Add(t, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                editOptRow->Add(aSw, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
            };
            addET("仅选工具", m_swSelectFirst);
            addET("切换轻提示", m_swHotkeyToast);
            addET("焦点随鼠标", m_swFocusFollow);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("编辑工具与焦点行为"), wxEmptyString, editOptRow);

            page->FitInside();
            return page;
        });

        addSidebarGroupLabel(sb, sbSz, "工程与系统", true);

        // --- Tab 0.5: 会话与外部工具 (Lazy) ---
        registerLazyTab(0, sb, sbSz, "会话与外部工具", MacIconId::OpenFolder, [this]() -> wxWindow* {
            const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
            COMMON_SETTINGS*      cfg = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr;
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("会话与外部工具"),
                wxString::FromUTF8("工程启动策略、最近工程列表与外部阅读/编辑程序路径"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("工程启动与历史记录"), c1s);

            m_swRememberFiles = new SequoiaToggleSwitch(c1, cfg ? cfg->m_Session.remember_open_files : false);
            AddSettingRow(c1, c1s, wxString::FromUTF8("打开工程时自动恢复上次未关闭的文件"),
                          wxString::FromUTF8("关闭则按需打开图纸，大幅加快多页大工程启动速度"),
                          m_swRememberFiles, false);

            auto* histRow = new wxBoxSizer(wxHORIZONTAL);
            m_historySizeInput = MakeSequoiaNumberInput(
                c1, wxString::Format(wxS("%d"), cfg ? std::clamp(cfg->m_System.file_history_size, 3, 30) : 12), 56);
            auto* hUnit = new wxStaticText(c1, wxID_ANY, wxString::FromUTF8("个"));
            hUnit->SetForegroundColour(pal.textSecondary);
            histRow->Add(m_historySizeInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            histRow->Add(hUnit, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("最近工程列表保留数量上限"),
                                   wxString::FromUTF8("显示在首页与「文件 → 最近工程」中的最大条数"), histRow);

            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("外部查看与编辑工具"), c2s);

            m_pdfModeSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("系统默认 PDF 阅读器"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("自定义程序"), wxEmptyString}});
            m_pdfModeSeg->SetSegmentMetricsDip(102, 27);
            m_pdfModeSeg->SetAccentHighlight(true);
            const bool useSysPdf = PgmOrNull() ? Pgm().UseSystemPdfBrowser() : true;
            m_pdfModeSeg->SetSelectedIndex(useSysPdf ? 0 : 1);
            AddSettingRow(c2, c2s, wxString::FromUTF8("PDF 图纸阅读器"),
                          wxString::FromUTF8("导出全套原理图/PCB PDF 后直接调用查看"), m_pdfModeSeg, false);

            auto makePathPickerRow = [&](wxWindow* aP, wxTextCtrl*& aOutTc, const wxString& aInit,
                                         const wxString& aHint, const wxString& aDlgTitle) {
                auto* r = new wxBoxSizer(wxHORIZONTAL);
                aOutTc = MakeSequoiaTextInput(aP, aInit, aHint, 220);
                auto* btn = new MacToolbarButton(aP, wxID_ANY, wxString::FromUTF8("浏览..."),
                                                 MacIconId::None, MacButtonVariant::Capsule);
                btn->SetMinHeightDip(27);
                btn->Bind(wxEVT_BUTTON, [this, aOutTc, aDlgTitle](wxCommandEvent&) {
                    wxFileDialog fd(this, aDlgTitle, wxEmptyString, aOutTc->GetValue(),
#ifdef __WXMSW__
                                    wxS("Executable (*.exe)|*.exe|All files (*.*)|*.*"),
#elif defined(__WXOSX__)
                                    wxS("Applications & Executables (*.app;*)|*.app;*|All files (*)|*"),
#else
                                    wxS("All files (*)|*"),
#endif
                                    wxFD_OPEN | wxFD_FILE_MUST_EXIST);
                    if (fd.ShowModal() == wxID_OK) aOutTc->SetValue(fd.GetPath());
                });
                r->Add(aOutTc, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
                r->Add(btn, 0, wxALIGN_CENTER_VERTICAL);
                return r;
            };

            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("自定义 PDF 阅读器路径"),
                                   wxString::FromUTF8("仅在上方选择「自定义程序」时生效"),
                                   makePathPickerRow(c2, m_pdfPathInput,
                                                     PgmOrNull() ? Pgm().GetPdfBrowserName() : wxString(),
                                                     wxString::FromUTF8("留空使用系统默认"),
                                                     wxString::FromUTF8("选择 PDF 阅读器")));

            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("外部文本编辑器"),
                                   wxString::FromUTF8("留空则使用系统默认文本编辑器（可填 VS Code 等）"),
                                   makePathPickerRow(c2, m_textEditorInput,
                                                     PgmOrNull() ? Pgm().GetTextEditor(false) : wxString(),
                                                     wxString::FromUTF8("默认跟随系统"),
                                                     wxString::FromUTF8("选择文本编辑器")));

            page->FitInside();
            return page;
        });

        // --- Tab 0.6: 版本控制与插件 (Lazy) ---
        registerLazyTab(0, sb, sbSz, "版本控制与插件", MacIconId::SyncEco, [this]() -> wxWindow* {
            const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
            COMMON_SETTINGS*      cfg = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr;
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("版本控制与插件接口"),
                wxString::FromUTF8("Git 仓库状态监测、作者信息与本地 IPC 插件 / Python 解释器"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("Git 仓库集成"), c1s);

            m_swGitEnable = new SequoiaToggleSwitch(c1, cfg ? cfg->m_Git.enableGit : true);
            AddSettingRow(c1, c1s, wxString::FromUTF8("启用工程树 Git 修改状态标记"),
                          wxString::FromUTF8("在左侧工程树显示已修改/新增状态点与右键 Git 操作"),
                          m_swGitEnable, false);

            auto* gitIntRow = new wxBoxSizer(wxHORIZONTAL);
            m_gitIntervalInput = MakeSequoiaNumberInput(
                c1, wxString::Format(wxS("%d"), cfg ? std::clamp(cfg->m_Git.updatInterval, 2, 120) : 5), 54);
            auto* secLbl = new wxStaticText(c1, wxID_ANY, wxString::FromUTF8("秒"));
            secLbl->SetForegroundColour(pal.textSecondary);
            gitIntRow->Add(m_gitIntervalInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            gitIntRow->Add(secLbl, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("状态自动刷新周期"),
                                   wxString::FromUTF8("后台轻量检测工作区 Git 变更状态"), gitIntRow);

            m_swGitDefaultAuthor = new SequoiaToggleSwitch(c1, cfg ? cfg->m_Git.useDefaultAuthor : true);
            AddSettingRow(c1, c1s, wxString::FromUTF8("使用系统全局 Git 作者信息"),
                          wxString::FromUTF8("自动读取 git config user.name 与 user.email"),
                          m_swGitDefaultAuthor);

            auto* authorRow = new wxBoxSizer(wxHORIZONTAL);
            m_gitAuthorInput = MakeSequoiaTextInput(c1, cfg ? cfg->m_Git.authorName : wxString(),
                                                    wxString::FromUTF8("作者姓名"), 120);
            m_gitEmailInput  = MakeSequoiaTextInput(c1, cfg ? cfg->m_Git.authorEmail : wxString(),
                                                    wxString::FromUTF8("author@example.com"), 165);
            authorRow->Add(m_gitAuthorInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            authorRow->Add(m_gitEmailInput, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("自定义 Git 提交作者（关闭全局默认时生效）"),
                                   wxEmptyString, authorRow);

            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("IPC 插件 API 与 Python 运行环境"), c2s);
            m_swApiEnable = new SequoiaToggleSwitch(c2, cfg ? cfg->m_Api.enable_server : true);
            AddSettingRow(c2, c2s, wxString::FromUTF8("启用本地 IPC 插件 API 服务"),
                          wxString::FromUTF8("允许外部自动化脚本与扩展插件通过本地接口与编辑器通信"),
                          m_swApiEnable, false);

            auto* pyRow = new wxBoxSizer(wxHORIZONTAL);
            m_pythonPathInput = MakeSequoiaTextInput(c2, cfg ? cfg->m_Api.python_interpreter : wxString(),
#ifdef __WXMSW__
                                                     wxString::FromUTF8("自动检测或浏览选择 python.exe"),
#else
                                                     wxString::FromUTF8("自动检测或浏览选择 python3"),
#endif
                                                     185);
            auto* btnAutoPy = new MacToolbarButton(c2, wxID_ANY, wxString::FromUTF8("自动检测"),
                                                   MacIconId::Refresh, MacButtonVariant::Capsule);
            btnAutoPy->SetMinHeightDip(27);
            btnAutoPy->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
#ifdef KICAD_IPC_API
                const wxString found = PYTHON_MANAGER::FindPythonInterpreter();
#else
                wxString found;
                for (const char* cand : {
                         "/opt/homebrew/bin/python3",
                         "/usr/local/bin/python3",
                         "/usr/bin/python3",
                     })
                {
                    if (wxFileName::IsFileExecutable(wxString::FromUTF8(cand)))
                    {
                        found = wxString::FromUTF8(cand);
                        break;
                    }
                }
#endif
                if (!found.IsEmpty())
                {
                    m_pythonPathInput->SetValue(found);
                    showStatusHint("已检测到 Python 3 解释器");
                }
                else
                {
                    showStatusHint("未在 PATH 中找到 Python 3", MacBadgeTone::Warning);
                }
            });
            auto* btnBrowsePy = new MacToolbarButton(c2, wxID_ANY, wxString::FromUTF8("浏览..."),
                                                     MacIconId::None, MacButtonVariant::Capsule);
            btnBrowsePy->SetMinHeightDip(27);
            btnBrowsePy->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                wxFileDialog fd(this, wxString::FromUTF8("选择 Python 3 解释器"), wxEmptyString,
                                m_pythonPathInput->GetValue(),
#ifdef __WXMSW__
                                wxS("Python (python*.exe)|python*.exe|All files (*.*)|*.*"),
#else
                                wxS("All files (*)|*"),
#endif
                                wxFD_OPEN | wxFD_FILE_MUST_EXIST);
                if (fd.ShowModal() == wxID_OK) m_pythonPathInput->SetValue(fd.GetPath());
            });
            pyRow->Add(m_pythonPathInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            pyRow->Add(btnAutoPy, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            pyRow->Add(btnBrowsePy, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("Python 3 解释器路径"),
                                   wxString::FromUTF8("用于运行第三方 Python 扩展插件"), pyRow);

            page->FitInside();
            return page;
        });

        // --- Tab 0.7: 缓存与系统维护 (Lazy, 100% Native Integrated, ZERO Legacy Fallback!) ---
        registerLazyTab(0, sb, sbSz, "缓存与系统维护", MacIconId::DeleteEraser, [this]() -> wxWindow* {
            const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
            COMMON_SETTINGS*      cfg = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr;
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("缓存与系统维护"),
                wxString::FromUTF8("已 100% 整合全部系统维护与重置功能，无需跳转任何旧版设置窗"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("3D 模型缓存清理"), c1s);
            auto* c3dRow = new wxBoxSizer(wxHORIZONTAL);
            m_clear3dDaysInput = MakeSequoiaNumberInput(
                c1, wxString::Format(wxS("%d"), cfg ? cfg->m_System.clear_3d_cache_interval : 30), 58);
            auto* dLbl = new wxStaticText(c1, wxID_ANY, wxString::FromUTF8("天"));
            dLbl->SetForegroundColour(pal.textSecondary);
            c3dRow->Add(m_clear3dDaysInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            c3dRow->Add(dLbl, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("自动清理超过指定天数未使用的 3D 缓存"),
                                   wxString::FromUTF8("设为 0 表示保留不自动清理"), c3dRow, false);

            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("快捷键与工作区状态重置"), c2s);

            auto makeMaintBtn = [&](const char* aLbl, MacButtonVariant aVar, std::function<void()> aFn) {
                auto* b = new MacToolbarButton(c2, wxID_ANY, wxString::FromUTF8(aLbl), MacIconId::None, aVar);
                b->SetMinHeightDip(28);
                b->Bind(wxEVT_BUTTON, [fn = std::move(aFn)](wxCommandEvent&) { fn(); });
                return b;
            };

            AddSettingRow(c2, c2s, wxString::FromUTF8("快捷键管理中心"),
                          wxString::FromUTF8("支持中文模糊/联想搜索全部原理图、PCB 与栅格快捷键"),
                          makeMaintBtn("打开快捷键中心 (Ctrl+Alt+K)", MacButtonVariant::Capsule, [this]() {
                              if (m_host)
                              {
                                  LIXTEEN_HOTKEYS_DIALOG hkDlg(this, m_host);
                                  hkDlg.ShowModal();
                              }
                          }), false);

            AddSettingRow(c2, c2s, wxString::FromUTF8("清除最近打开工程历史"),
                          wxString::FromUTF8("清空首页与「文件 → 最近工程」中的历史条目"),
                          makeMaintBtn("清除历史", MacButtonVariant::Capsule, [this]() {
                              if (PgmOrNull())
                              {
                                  Pgm().GetSettingsManager().ClearFileHistory();
                                  if (m_host && m_host->ManagerFrame())
                                      m_host->ManagerFrame()->Kiway().ClearFileHistory();
                                  showStatusHint("已清除最近工程历史");
                              }
                          }));

            AddSettingRow(c2, c2s, wxString::FromUTF8("重置全部「不再提示」确认框"),
                          wxString::FromUTF8("恢复所有曾勾选“下次不再提示”的引导或警告提示"),
                          makeMaintBtn("重置提示", MacButtonVariant::Capsule, [this]() {
                              if (COMMON_SETTINGS* s = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr)
                              {
                                  s->m_DoNotShowAgain = {};
                                  s->SaveToFile(Pgm().GetSettingsManager().GetPathForSettingsFile(s));
                              }
                              KIDIALOG::ClearDoNotShowAgainDialogs();
                              showStatusHint("已重置全部不再提示弹窗");
                          }));

            AddSettingRow(c2, c2s, wxString::FromUTF8("重置全部对话框尺寸与记忆状态"),
                          wxString::FromUTF8("多屏拔插后若弹窗位置偏移，一键恢复居中默认状态"),
                          makeMaintBtn("重置弹窗状态", MacButtonVariant::Capsule, [this]() {
                              if (COMMON_SETTINGS* s = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr)
                              {
                                  s->m_DoNotShowAgain = {};
                                  s->CsInternals().m_dialogControlValues = {};
                                  s->SaveToFile(Pgm().GetSettingsManager().GetPathForSettingsFile(s));
                              }
                              KIDIALOG::ClearDoNotShowAgainDialogs();
                              showStatusHint("已重置全部对话框记忆状态");
                          }));

            AddSettingRow(c2, c2s, wxString::FromUTF8("恢复全部软件设置为出厂默认"),
                          wxString::FromUTF8("将清空通用偏好设置并恢复初始默认配置"),
                          makeMaintBtn("全部恢复默认...", MacButtonVariant::DangerSoft, [this]() {
                              if (IsOK(this, wxString::FromUTF8("确定将全部通用设置恢复为出厂默认值吗？")))
                              {
                                  if (PgmOrNull())
                                  {
                                      Pgm().GetSettingsManager().ResetToDefaults();
                                      showStatusHint("已恢复全部出厂默认设置", MacBadgeTone::Warning);
                                  }
                              }
                          }));

            page->FitInside();
            return page;
        });
    }

    // ==================== SCOPE 1: SCHEMATIC SETTINGS (5 ILLUSTRATED TABS) ====================
    void buildSchematicScope()
    {
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        const LixteenUiPreferences prefs = m_host ? m_host->GetUiPreferences() : LixteenUiPreferences{};

        wxPanel*    sb   = m_sidebarPanels[1];
        wxBoxSizer* sbSz = m_sidebarSizers[1];
        addSidebarGroupLabel(sb, sbSz, "原理图编辑器", false);

        // --- Tab 1.1: 连线、总线与拖拽 (Illustrated SVG Cards!) ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("原理图连线、总线与拖拽行为"),
                wxString::FromUTF8("图文直选默认连线折角与直接拖动器件行为，支持自动起线与字段避让"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("默认连线拐角模式（图文直选）"), c1s);

            m_schLineMode = m_schSnap.value("line_mode", 1);  // 0=Free, 1=90, 2=45
            auto* wireGrid = new wxGridSizer(1, 3, FromDIP(8), FromDIP(10));

            auto makeWireCard = [&](int aMode, const char* aTitle, const char* aSub, const char* aTag,
                                    SequoiaVisualChoiceCard::DiagramDrawFn aDraw) {
                auto* card = new SequoiaVisualChoiceCard(
                    c1, wxString::FromUTF8(aTitle), wxString::FromUTF8(aSub),
                    wxString::FromUTF8(aTag), false, std::move(aDraw));
                card->SetSelected(m_schLineMode == aMode);
                m_schWireCards.push_back({aMode, card});
                card->SetOnClick([this, aMode]() {
                    m_schLineMode = aMode;
                    for (auto& [m, w] : m_schWireCards) w->SetSelected(m == aMode);
                });
                wireGrid->Add(card, 1, wxEXPAND);
            };

            makeWireCard(1, "90° 正交连线", "横平竖直工程规范，空格切先横/先竖", "推荐",
                         [](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                             const double x0 = r.x + r.width * 0.16, y0 = r.y + r.height * 0.74;
                             const double x1 = r.x + r.width * 0.84, y1 = r.y + r.height * 0.26;
                             const double xm = r.x + r.width * 0.52;
                             gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(29, 78, 216), 2.5).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                             wxPoint2DDouble pts[4] = {{x0, y0}, {xm, y0}, {xm, y1}, {x1, y1}};
                             gc.StrokeLines(4, pts);
                             gc.SetPen(*wxTRANSPARENT_PEN);
                             gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(220, 38, 38))));
                             gc.DrawEllipse(x0 - 3.5, y0 - 3.5, 7, 7);
                             gc.DrawEllipse(x1 - 3.5, y1 - 3.5, 7, 7);
                         });
            makeWireCard(2, "45° 与 90° 斜线", "适合桥式整流、差分扇出与总线入口", "",
                         [](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                             const double x0 = r.x + r.width * 0.16, y0 = r.y + r.height * 0.74;
                             const double x1 = r.x + r.width * 0.84, y1 = r.y + r.height * 0.26;
                             const double xa = r.x + r.width * 0.38, xb = r.x + r.width * 0.62;
                             gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(29, 78, 216), 2.5).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                             wxPoint2DDouble pts[4] = {{x0, y0}, {xa, y0}, {xb, y1}, {x1, y1}};
                             gc.StrokeLines(4, pts);
                             gc.SetPen(*wxTRANSPARENT_PEN);
                             gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(220, 38, 38))));
                             gc.DrawEllipse(x0 - 3.5, y0 - 3.5, 7, 7);
                             gc.DrawEllipse(x1 - 3.5, y1 - 3.5, 7, 7);
                         });
            makeWireCard(0, "任意自由角度", "无角度约束，自由连接任意两点", "",
                         [](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                             const double x0 = r.x + r.width * 0.16, y0 = r.y + r.height * 0.74;
                             const double x1 = r.x + r.width * 0.84, y1 = r.y + r.height * 0.26;
                             gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(29, 78, 216), 2.5).Cap(wxCAP_ROUND)));
                             gc.StrokeLine(x0, y0, x1, y1);
                             gc.SetPen(*wxTRANSPARENT_PEN);
                             gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(220, 38, 38))));
                             gc.DrawEllipse(x0 - 3.5, y0 - 3.5, 7, 7);
                             gc.DrawEllipse(x1 - 3.5, y1 - 3.5, 7, 7);
                         });
            c1s->Add(wireGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

            // Card 2: Drag vs Move Visual Comparison + Toggles
            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("直接拖动器件行为对比"), c2s);
            m_schDragIsMove = m_schSnap.value("drag_is_move", false);

            auto* dragGrid = new wxGridSizer(1, 2, FromDIP(8), FromDIP(10));
            auto makeDragCard = [&](bool aIsMove, const char* aTitle, const char* aSub, const char* aTag,
                                    SequoiaVisualChoiceCard::DiagramDrawFn aDraw) {
                auto* card = new SequoiaVisualChoiceCard(
                    c2, wxString::FromUTF8(aTitle), wxString::FromUTF8(aSub),
                    wxString::FromUTF8(aTag), false, std::move(aDraw));
                card->SetSelected(m_schDragIsMove == aIsMove);
                m_schDragCards.push_back({aIsMove, card});
                card->SetOnClick([this, aIsMove]() {
                    m_schDragIsMove = aIsMove;
                    for (auto& [im, w] : m_schDragCards) w->SetSelected(im == aIsMove);
                });
                dragGrid->Add(card, 1, wxEXPAND);
            };
            makeDragCard(false, "拖拽并保持导线连接 (Drag)", "拖动器件时相连导线自动正交拉伸不断开", "推荐",
                         [](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                             const double cx = r.x + r.width * 0.5, cy = r.y + r.height * 0.40;
                             const double bw = 38, bh = 20;
                             gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(29, 78, 216), 2.2)));
                             wxPoint2DDouble lp[4] = {{r.x + 12.0, r.y + r.height * 0.72}, {cx - 34, r.y + r.height * 0.72}, {cx - 34, cy}, {cx - bw * 0.5, cy}};
                             wxPoint2DDouble rp[4] = {{cx + bw * 0.5, cy}, {cx + 34, cy}, {cx + 34, r.y + r.height * 0.72}, {r.GetRight() - 12.0, r.y + r.height * 0.72}};
                             gc.StrokeLines(4, lp);
                             gc.StrokeLines(4, rp);
                             gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(254, 243, 199))));
                             gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(154, 52, 18), 1.8)));
                             gc.DrawRoundedRectangle(cx - bw * 0.5, cy - bh * 0.5, bw, bh, 3);
                         });
            makeDragCard(true, "仅移动器件本体 (Move)", "拖动时脱离原有导线，便于快速拆离替换", "",
                         [](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                             const double cx = r.x + r.width * 0.5, cy = r.y + r.height * 0.30;
                             const double bw = 38, bh = 20;
                             gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(254, 243, 199))));
                             gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(154, 52, 18), 1.8)));
                             gc.DrawRoundedRectangle(cx - bw * 0.5, cy - bh * 0.5, bw, bh, 3);
                             const double ly = r.y + r.height * 0.76;
                             gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(148, 163, 184), 2.0).Style(wxPENSTYLE_SHORT_DASH)));
                             gc.StrokeLine(r.x + 12.0, ly, cx - 24, ly);
                             gc.StrokeLine(cx + 24, ly, r.GetRight() - 12.0, ly);
                             gc.SetPen(*wxTRANSPARENT_PEN);
                             gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(220, 38, 38))));
                             gc.DrawEllipse(cx - 27, ly - 3, 6, 6);
                             gc.DrawEllipse(cx + 21, ly - 3, 6, 6);
                         });
            c2s->Add(dragGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

            m_swSchAutoWire    = new SequoiaToggleSwitch(c2, m_schSnap.value("auto_start_wires", true));
            m_swSchAutoPlace   = new SequoiaToggleSwitch(c2, m_schSnap.value("autoplace_enable", true));
            m_swSchEscClear    = new SequoiaToggleSwitch(c2, m_schSnap.value("esc_clears_net_highlight", true));
            m_swSchPinSwap     = new SequoiaToggleSwitch(c2, m_schSnap.value("allow_unconstrained_pin_swaps", false));
            auto* schEditToggles = new wxBoxSizer(wxHORIZONTAL);
            auto addST = [&](const char* aL, SequoiaToggleSwitch* aSw) {
                auto* t = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(aL));
                t->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
                t->SetForegroundColour(pal.textSecondary);
                schEditToggles->Add(t, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                schEditToggles->Add(aSw, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            };
            addST("点脚起线", m_swSchAutoWire);
            addST("字段避让", m_swSchAutoPlace);
            addST("ESC清高亮", m_swSchEscClear);
            addST("换引脚", m_swSchPinSwap);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("智能连线与交互开关"), wxEmptyString, schEditToggles);

            auto* repRow = new wxBoxSizer(wxHORIZONTAL);
            m_schRepXInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%g"), m_schSnap.value("repeat_offset_x_mil", 0.0)), 52);
            m_schRepYInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%g"), m_schSnap.value("repeat_offset_y_mil", 100.0)), 52);
            m_schRepIncInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%d"), m_schSnap.value("repeat_label_inc", 1)), 44);
            auto addNumTag = [&](wxSizer* s, const char* l, wxTextCtrl* tc, const char* u) {
                auto* a = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(l));
                a->SetForegroundColour(pal.textSecondary);
                s->Add(a, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
                s->Add(tc, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
                if (u && *u)
                {
                    auto* b = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(u));
                    b->SetForegroundColour(pal.textSecondary);
                    s->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
                }
            };
            addNumTag(repRow, "X", m_schRepXInput, "mil");
            addNumTag(repRow, "Y", m_schRepYInput, "mil");
            addNumTag(repRow, "递增", m_schRepIncInput, "");
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("重复粘贴（Insert）偏移量与标号步进"), wxEmptyString, repRow);

            page->FitInside();
            registerTab(1, sb, sbSz, "连线、总线与拖拽", MacIconId::DrawWire, page);
        }

        // --- Tab 1.2: 显示、图纸与节点 (Wire Hop-Over SVG + Live Junction Dot Adjuster!) ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("原理图显示、图纸保护与节点样式"),
                wxString::FromUTF8("十字交叉跳线弧图文直选、连线节点圆点实时调节与页框防越界保护"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("不相连导线十字交叉跳线弧（Wire Hop-Over · 图文直选）"), c1s);

            m_schHopChoice = std::clamp(m_schSnap.value("hop_over_size_choice", 0), 0, 2);
            auto* hopGrid = new wxGridSizer(1, 3, FromDIP(8), FromDIP(10));
            auto makeHopCard = [&](int aChoice, const char* aTitle, const char* aSub, const char* aTag, double aArcR) {
                auto* card = new SequoiaVisualChoiceCard(
                    c1, wxString::FromUTF8(aTitle), wxString::FromUTF8(aSub), wxString::FromUTF8(aTag), false,
                    [aArcR](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                        const double cx = r.x + r.width * 0.5, cy = r.y + r.height * 0.5;
                        gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(29, 78, 216), 2.4).Cap(wxCAP_ROUND)));
                        gc.StrokeLine(cx, r.y + 8.0, cx, r.GetBottom() - 8.0);
                        if (aArcR <= 0.5)
                        {
                            gc.StrokeLine(r.x + 14.0, cy, r.GetRight() - 14.0, cy);
                        }
                        else
                        {
                            wxGraphicsPath p = gc.CreatePath();
                            p.MoveToPoint(r.x + 14.0, cy);
                            p.AddLineToPoint(cx - aArcR, cy);
                            p.AddArc(cx, cy, aArcR, M_PI, 0.0, true);
                            p.AddLineToPoint(r.GetRight() - 14.0, cy);
                            gc.StrokePath(p);
                        }
                    });
                card->SetSelected(m_schHopChoice == aChoice);
                m_schHopCards.push_back({aChoice, card});
                card->SetOnClick([this, aChoice]() {
                    m_schHopChoice = aChoice;
                    for (auto& [ch, w] : m_schHopCards) w->SetSelected(ch == aChoice);
                });
                hopGrid->Add(card, 1, wxEXPAND);
            };
            makeHopCard(0, "无跳线弧", "十字直穿无点表示不相连（现代标准）", "推荐", 0.0);
            makeHopCard(1, "小跳线弧", "紧凑跨越小弧，兼顾高密度与清晰辨识", "", 7.5);
            makeHopCard(2, "标准大跳线弧", "大幅跨越圆弧，纸质审图一目了然", "", 11.5);
            c1s->Add(hopGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

            // Card 2: Independent Live Junction Dot Size Adjuster!
            wxBoxSizer* c2s = nullptr;
            m_schJunctionMil = std::clamp(m_schSnap.value("default_junction_size_mil", 36.0), 0.0, 100.0);
            m_schJunctionChoice = std::clamp(m_schSnap.value("junction_size_choice", 3), 0, 4);
            m_junctionBadge = new MacStatusBadge(
                page, wxString::Format(wxString::FromUTF8("直径 %g mil"), m_schJunctionMil),
                MacBadgeTone::Accent, true);
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("连线节点圆点大小（Junction Dot Size · 实时调节）"),
                                       c2s, m_junctionBadge);

            auto* jRow = new wxBoxSizer(wxHORIZONTAL);
            m_junctionPreviewBox = new SequoiaLiveDiagramBox(
                c2, 92, 52, false,
                [this](wxDC&, wxGraphicsContext& gc, const wxSize& sz, const MacThemePalette&) {
                    const double cx = sz.x * 0.5, cy = sz.y * 0.44;
                    gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(29, 78, 216), 2.4).Cap(wxCAP_ROUND)));
                    gc.StrokeLine(10.0, cy, sz.x - 10.0, cy);
                    gc.StrokeLine(cx, cy, cx, sz.y - 8.0);
                    if (m_schJunctionMil > 0.5)
                    {
                        const double r = std::clamp(m_schJunctionMil * 0.145, 2.2, 11.5);
                        gc.SetPen(*wxTRANSPARENT_PEN);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(22, 163, 74))));
                        gc.DrawEllipse(cx - r, cy - r, r * 2.0, r * 2.0);
                    }
                });
            jRow->Add(m_junctionPreviewBox, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));

            m_junctionSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("无"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("极小"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("小"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("标准"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("大"), wxEmptyString}});
            m_junctionSeg->SetSegmentMetricsDip(46, 27);
            m_junctionSeg->SetAccentHighlight(true);
            m_junctionSeg->SetSelectedIndex(m_schJunctionChoice);

            m_junctionMilInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%g"), m_schJunctionMil), 54);
            auto* jMilLbl = new wxStaticText(c2, wxID_ANY, wxS("mil"));
            jMilLbl->SetForegroundColour(pal.textSecondary);

            m_junctionSeg->SetOnChanged([this](int aIdx) {
                static constexpr double kMils[5] = {0.0, 20.0, 28.0, 36.0, 50.0};
                m_schJunctionChoice = std::clamp(aIdx, 0, 4);
                m_schJunctionMil    = kMils[m_schJunctionChoice];
                m_junctionMilInput->ChangeValue(wxString::Format(wxS("%g"), m_schJunctionMil));
                m_junctionBadge->SetBadge(
                    m_schJunctionMil <= 0.1 ? wxString::FromUTF8("无节点")
                                            : wxString::Format(wxString::FromUTF8("直径 %g mil"), m_schJunctionMil),
                    MacBadgeTone::Accent, true);
                m_junctionPreviewBox->Refresh(false);
            });
            m_junctionMilInput->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
                double v = 0.0;
                if (m_junctionMilInput->GetValue().ToDouble(&v))
                {
                    m_schJunctionMil = std::clamp(v, 0.0, 100.0);
                    m_junctionBadge->SetBadge(
                        m_schJunctionMil <= 0.1 ? wxString::FromUTF8("无节点")
                                                : wxString::Format(wxString::FromUTF8("自定义 %g mil"), m_schJunctionMil),
                        MacBadgeTone::Accent, true);
                    m_junctionPreviewBox->Refresh(false);
                }
            });

            jRow->Add(m_junctionSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            jRow->Add(m_junctionMilInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            jRow->Add(jMilLbl, 0, wxALIGN_CENTER_VERTICAL);
            c2s->Add(jRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

            // Card 3: Page Boundary Protection & ERC Markers
            wxBoxSizer* c3s = nullptr;
            auto* c3 = AddSettingsCard(page, body, wxString::FromUTF8("图纸页框保护与辅助显示"), c3s);

            m_swSchPageProtect = new SequoiaToggleSwitch(c3, prefs.sch_page_protect);
            AddSettingRow(c3, c3s, wxString::FromUTF8("默认开启原理图页框边界保护"),
                          wxString::FromUTF8("禁止器件与连线越出图幅边框，确保 PDF 出图完整不裁切"),
                          m_swSchPageProtect, false);

            m_swSchHiddenPins  = new SequoiaToggleSwitch(c3, m_schSnap.value("show_hidden_pins", false));
            m_swSchFpPreview   = new SequoiaToggleSwitch(c3, m_schSnap.value("footprint_preview", true));
            m_swSchErcErr      = new SequoiaToggleSwitch(c3, m_schSnap.value("show_erc_errors", true));
            m_swSchErcWarn     = new SequoiaToggleSwitch(c3, m_schSnap.value("show_erc_warnings", true));
            auto* visRow = new wxBoxSizer(wxHORIZONTAL);
            auto addVT = [&](const char* aL, SequoiaToggleSwitch* aSw) {
                auto* t = new wxStaticText(c3, wxID_ANY, wxString::FromUTF8(aL));
                t->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
                t->SetForegroundColour(pal.textSecondary);
                visRow->Add(t, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                visRow->Add(aSw, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            };
            addVT("隐藏引脚", m_swSchHiddenPins);
            addVT("封装预览", m_swSchFpPreview);
            addVT("ERC错误", m_swSchErcErr);
            addVT("ERC警告", m_swSchErcWarn);
            AddSettingRowWithSizer(c3, c3s, wxString::FromUTF8("画布辅助元素与 ERC 标记"), wxEmptyString, visRow);

            page->FitInside();
            registerTab(1, sb, sbSz, "显示、图纸与节点", MacIconId::Appearance, page);
        }

        // --- Tab 1.3: 原理图栅格与吸附 ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("原理图栅格与吸附"),
                wxString::FromUTF8("控制背景网格显示、视觉样式与快捷步进（按 G 切换 / Shift+G 自定义）"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("原理图背景栅格"), c1s);

            m_swSchGridShow = new SequoiaToggleSwitch(c1, m_schSnap.value("grid_show", true));
            AddSettingRow(c1, c1s, wxString::FromUTF8("显示原理图背景栅格"), wxEmptyString, m_swSchGridShow, false);

            m_schGridStyleSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("点状"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("线状"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("小十字"), wxEmptyString}});
            m_schGridStyleSeg->SetSegmentMetricsDip(68, 27);
            m_schGridStyleSeg->SetAccentHighlight(true);
            m_schGridStyleSeg->SetSelectedIndex(std::clamp(m_schSnap.value("grid_style", 0), 0, 2));
            AddSettingRow(c1, c1s, wxString::FromUTF8("栅格视觉样式"), wxEmptyString, m_schGridStyleSeg);

            auto* btnQuickGrid = new MacToolbarButton(c1, wxID_ANY, wxString::FromUTF8("自定义栅格间距 (Shift+G)..."),
                                                      MacIconId::GridUnit, MacButtonVariant::Capsule);
            btnQuickGrid->SetMinHeightDip(28);
            btnQuickGrid->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_host) m_host->OpenQuickGridPropertiesDialog(FRAME_SCH);
            });
            AddSettingRow(c1, c1s, wxString::FromUTF8("常用栅格与自定义 X/Y 步进"),
                          wxString::FromUTF8("推荐 50 mil 对齐器件引脚、10 mil 精调文字与标号"),
                          btnQuickGrid);

            page->FitInside();
            registerTab(1, sb, sbSz, "栅格与吸附", MacIconId::GridUnit, page);
        }

        // --- Tab 1.4: 配色与外观 ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("原理图配色与外观"),
                wxString::FromUTF8("一键切换原理图图纸配色方案，独立控制图纸底色与导线、器件颜色"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("原理图预设配色主题"), c1s);

            m_schColorSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("暖白图纸"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("深色暗夜"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("护眼浅绿"), wxEmptyString}});
            m_schColorSeg->SetSegmentMetricsDip(86, 28);
            m_schColorSeg->SetAccentHighlight(true);
            const std::string curSchCol = m_schSnap.value("color_theme", prefs.color_theme);
            int scIdx = 0;
            if (curSchCol.find("dark") != std::string::npos) scIdx = 1;
            else if (curSchCol.find("eyecare") != std::string::npos) scIdx = 2;
            m_schColorSeg->SetSelectedIndex(scIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("原理图主题配色方案"),
                          wxString::FromUTF8("应用后立即刷新当前打开的原理图画布"), m_schColorSeg, false);

            page->FitInside();
            registerTab(1, sb, sbSz, "配色与外观", MacIconId::Appearance, page);
        }

        addSidebarGroupLabel(sb, sbSz, "物料字段与符号", true);

        // --- Tab 1.5: 字段模板与符号编辑 ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("字段模板与符号编辑默认参数"),
                wxString::FromUTF8("统一新器件默认物料属性字段、电源作用域与默认文字/导线尺寸"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("默认附加物料字段与电源作用域"), c1s);

            const std::string defFields = m_schSnap.value("field_names", std::string("Voltage;Tolerance;Power;MPN;LCSC"));
            m_schFieldNamesInput = MakeSequoiaTextInput(c1, wxString::FromUTF8(defFields),
                                                        wxS("Voltage;Tolerance;Power;MPN;LCSC"), 260);
            AddSettingRow(c1, c1s, wxString::FromUTF8("默认附加字段模板（分号分隔）"),
                          wxString::FromUTF8("用于快速替换筛选与 BOM 导出"), m_schFieldNamesInput, false);

            m_schPowerScopeSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("全局电源"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("局部电源"), wxEmptyString}});
            m_schPowerScopeSeg->SetSegmentMetricsDip(80, 27);
            m_schPowerScopeSeg->SetAccentHighlight(true);
            m_schPowerScopeSeg->SetSelectedIndex(m_schSnap.value("new_power_symbols", 1) == 2 ? 1 : 0);
            AddSettingRow(c1, c1s, wxString::FromUTF8("新电源符号默认网络作用域"),
                          wxString::FromUTF8("全局电源跨页自动互联；局部电源仅在当前子页生效"),
                          m_schPowerScopeSeg);

            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("默认文字高度与线宽"), c2s);
            auto* dimRow = new wxBoxSizer(wxHORIZONTAL);
            m_schDefTextMil = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%g"), m_schSnap.value("default_text_size_mil", 50.0)), 52);
            m_schDefWireMil = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%g"), m_schSnap.value("default_wire_thickness_mil", 6.0)), 52);
            m_schDefBusMil  = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%g"), m_schSnap.value("default_bus_thickness_mil", 12.0)), 52);
            auto addDT = [&](const char* l, wxTextCtrl* tc) {
                auto* a = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(l));
                a->SetForegroundColour(pal.textSecondary);
                auto* b = new wxStaticText(c2, wxID_ANY, wxS("mil"));
                b->SetForegroundColour(pal.textSecondary);
                dimRow->Add(a, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
                dimRow->Add(tc, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
                dimRow->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            };
            addDT("字高", m_schDefTextMil);
            addDT("导线", m_schDefWireMil);
            addDT("总线", m_schDefBusMil);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("默认文本与导线尺寸"), wxEmptyString, dimRow, false);

            page->FitInside();
            registerTab(1, sb, sbSz, "字段模板与符号编辑", MacIconId::Properties, page);
        }
    }

    // ==================== SCOPE 2: PCB SETTINGS (7 ILLUSTRATED TABS) ====================
    void buildPcbScope()
    {
        const MacThemePalette      pal   = GetMacPalette(LixteenGetActiveThemeMode());
        const LixteenUiPreferences prefs = m_host ? m_host->GetUiPreferences() : LixteenUiPreferences{};

        wxPanel*    sb   = m_sidebarPanels[2];
        wxBoxSizer* sbSz = m_sidebarSizers[2];
        addSidebarGroupLabel(sb, sbSz, "PCB 布局布线与工艺", false);

        // --- Tab 2.1: 动态铜皮与焊盘连接 (Illustrated AD/Allegro Grade!) ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("动态铜皮与焊盘连接"),
                wxString::FromUTF8("图文直选焊盘连接方式、过孔独立全连策略、最小铺铜宽度与死铜移除规范"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("贴片 / 插件焊盘默认铺铜连接方式（图文直选）"), c1s);

            m_pcbPadConn = m_pcbSnap.value("pad_connection", prefs.pcb_copper_pad_conn);
            auto* padGrid = new wxGridSizer(1, 3, FromDIP(8), FromDIP(10));
            auto makePadConnCard = [&](int aMode, const char* aTitle, const char* aSub, const char* aTag) {
                auto* card = new SequoiaVisualChoiceCard(
                    c1, wxString::FromUTF8(aTitle), wxString::FromUTF8(aSub), wxString::FromUTF8(aTag), true,
                    [aMode](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                        const double cx = r.x + r.width * 0.5, cy = r.y + r.height * 0.5;
                        gc.SetPen(*wxTRANSPARENT_PEN);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(185, 28, 28))));
                        gc.DrawRoundedRectangle(r.x + 8, r.y + 6, r.width - 16, r.height - 12, 5);

                        if (aMode == 1 || aMode == 0)
                        {
                            gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(20, 25, 35))));
                            gc.DrawEllipse(cx - 18, cy - 18, 36, 36);
                        }
                        if (aMode == 1)
                        {
                            // 4 thermal relief spokes
                            gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(220, 38, 38))));
                            gc.DrawRectangle(cx - 3.5, cy - 19, 7, 38);
                            gc.DrawRectangle(cx - 19, cy - 3.5, 38, 7);
                        }
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(234, 179, 8))));
                        gc.DrawEllipse(cx - 10, cy - 10, 20, 20);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(20, 25, 35))));
                        gc.DrawEllipse(cx - 4.5, cy - 4.5, 9, 9);
                    });
                card->SetSelected(m_pcbPadConn == aMode);
                m_pcbPadConnCards.push_back({aMode, card});
                card->SetOnClick([this, aMode]() {
                    m_pcbPadConn = aMode;
                    for (auto& [m, w] : m_pcbPadConnCards) w->SetSelected(m == aMode);
                });
                padGrid->Add(card, 1, wxEXPAND);
            };
            makePadConnCard(1, "十字热风连接", "Thermal Relief 4 桥，焊接不吸热防虚焊", "推荐");
            makePadConnCard(2, "全铜直连 (Solid)", "360° 全铜直连，大电流/散热底盘首选", "");
            makePadConnCard(0, "仅避让不连接", "保持完整隔离环，不与该铜皮连通", "");
            c1s->Add(padGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

            auto* spokeRow = new wxBoxSizer(wxHORIZONTAL);
            m_pcbSpokeWInput = MakeSequoiaNumberInput(
                c1, wxString::FromUTF8(lixteen::units::LengthText(m_pcbSnap.value("spoke_width_mm", prefs.pcb_copper_spoke_width_mm), false)), 58);
            m_pcbThermalGapInput = MakeSequoiaNumberInput(
                c1, wxString::FromUTF8(lixteen::units::LengthText(m_pcbSnap.value("thermal_gap_mm", prefs.pcb_copper_gap_mm), false)), 58);
            auto addMm = [&](wxWindow* p, wxSizer* s, const char* l, wxTextCtrl* tc) {
                auto* a = new wxStaticText(p, wxID_ANY, wxString::FromUTF8(l));
                a->SetForegroundColour(pal.textSecondary);
                auto* b = new wxStaticText(p, wxID_ANY, wxS("mm"));
                b->SetForegroundColour(pal.textSecondary);
                s->Add(a, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                s->Add(tc, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
                s->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
            };
            addMm(c1, spokeRow, "桥宽", m_pcbSpokeWInput);
            addMm(c1, spokeRow, "隔离间隙", m_pcbThermalGapInput);
            AddSettingRowWithSizer(c1, c1s, wxString::FromUTF8("热风焊盘桥宽与隔离间隙"),
                                   wxString::FromUTF8("控制十字热风连接桥的铜宽与反焊盘避让间距"), spokeRow);

            // Card 2: Via Solid Strategy & Dynamic Update
            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("过孔独立连接策略与动态重铺"), c2s);
            m_pcbViaSolid = prefs.pcb_copper_via_solid;

            auto* viaGrid = new wxGridSizer(1, 2, FromDIP(8), FromDIP(10));
            auto makeViaCard = [&](bool aViaSolid, const char* aTitle, const char* aSub, const char* aTag) {
                auto* card = new SequoiaVisualChoiceCard(
                    c2, wxString::FromUTF8(aTitle), wxString::FromUTF8(aSub), wxString::FromUTF8(aTag), true,
                    [aViaSolid](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                        gc.SetPen(*wxTRANSPARENT_PEN);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(29, 78, 216))));
                        gc.DrawRoundedRectangle(r.x + 8, r.y + 6, r.width - 16, r.height - 12, 5);
                        const double cy = r.y + r.height * 0.5;
                        const double lx = r.x + r.width * 0.30, rx = r.x + r.width * 0.70;
                        // Left: Thermal pad
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(20, 25, 35))));
                        gc.DrawEllipse(lx - 15, cy - 15, 30, 30);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(37, 99, 235))));
                        gc.DrawRectangle(lx - 3, cy - 16, 6, 32);
                        gc.DrawRectangle(lx - 16, cy - 3, 32, 6);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(234, 179, 8))));
                        gc.DrawEllipse(lx - 8.5, cy - 8.5, 17, 17);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(20, 25, 35))));
                        gc.DrawEllipse(lx - 4, cy - 4, 8, 8);
                        // Right: Via (Solid or Thermal)
                        if (!aViaSolid)
                        {
                            gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(20, 25, 35))));
                            gc.DrawEllipse(rx - 13, cy - 13, 26, 26);
                            gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(37, 99, 235))));
                            gc.DrawRectangle(rx - 2.5, cy - 14, 5, 28);
                            gc.DrawRectangle(rx - 14, cy - 2.5, 28, 5);
                        }
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(148, 163, 184))));
                        gc.DrawEllipse(rx - 7.5, cy - 7.5, 15, 15);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(20, 25, 35))));
                        gc.DrawEllipse(rx - 3.5, cy - 3.5, 7, 7);
                    });
                card->SetSelected(m_pcbViaSolid == aViaSolid);
                m_pcbViaCards.push_back({aViaSolid, card});
                card->SetOnClick([this, aViaSolid]() {
                    m_pcbViaSolid = aViaSolid;
                    for (auto& [vs, w] : m_pcbViaCards) w->SetSelected(vs == aViaSolid);
                });
                viaGrid->Add(card, 1, wxEXPAND);
            };
            makeViaCard(true, "焊盘热风 + 过孔全连接", "兼顾焊接工艺与地孔/电源孔低感高效散热", "行业标配");
            makeViaCard(false, "焊盘与过孔均十字热风", "适用于特殊波峰焊或需手工返修通孔板", "");
            c2s->Add(viaGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

            m_pcbDynamicSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("实时动态重铺 (Dynamic)"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("手动按 B 重铺 (Static)"), wxEmptyString}});
            m_pcbDynamicSeg->SetSegmentMetricsDip(120, 27);
            m_pcbDynamicSeg->SetAccentHighlight(true);
            m_pcbDynamicSeg->SetSelectedIndex(prefs.pcb_copper_dynamic_live ? 0 : 1);
            AddSettingRow(c2, c2s, wxString::FromUTF8("动态铜皮更新模式"),
                          wxString::FromUTF8("实时动态重铺在移动走线/器件后自动平滑避让；超大板可切手动"),
                          m_pcbDynamicSeg);

            // Card 3: Min Copper Width, Dead Copper Standard & Corner Smoothing!
            wxBoxSizer* c3s = nullptr;
            auto* c3 = AddSettingsCard(page, body, wxString::FromUTF8("动态铺铜尺寸下限、死铜移除规范与外角圆滑"), c3s);

            auto* minWRow = new wxBoxSizer(wxHORIZONTAL);
            m_pcbMinWidthInput = MakeSequoiaNumberInput(
                c3, wxString::FromUTF8(lixteen::units::LengthText(m_pcbSnap.value("min_width_mm", prefs.pcb_copper_min_width_mm), false)), 58);
            m_pcbClearanceInput = MakeSequoiaNumberInput(
                c3, wxString::FromUTF8(lixteen::units::LengthText(m_pcbSnap.value("clearance_mm", prefs.pcb_copper_clearance_mm), false)), 58);
            addMm(c3, minWRow, "最小宽", m_pcbMinWidthInput);
            addMm(c3, minWRow, "间距", m_pcbClearanceInput);
            AddSettingRowWithSizer(c3, c3s, wxString::FromUTF8("最小可铺铜宽度 (Min Width) 与默认铜皮间距"),
                                   wxString::FromUTF8("窄于最小宽度的缝隙自动不灌铜，彻底防止细碎铜丝起皮"),
                                   minWRow, false);

            m_pcbIslandSeg = new MacSegmentedControl(
                c3, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("始终移除全部死铜"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("小于面积阈值移除"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("保留不移除"), wxEmptyString}});
            m_pcbIslandSeg->SetSegmentMetricsDip(86, 27);
            m_pcbIslandSeg->SetAccentHighlight(true);
            const int initIslandMode = std::clamp(m_pcbSnap.value("island_mode", prefs.pcb_copper_island_mode), 0, 2);
            m_pcbIslandSeg->SetSelectedIndex(initIslandMode);
            AddSettingRow(c3, c3s, wxString::FromUTF8("自动移除死铜孤岛规范标准 (Remove Islands)"),
                          wxString::FromUTF8("清除悬空无网络死铜，消除 EMI 天线效应；或按面积阈值保留散热铜皮"),
                          m_pcbIslandSeg);

            const double initAreaMm2 = m_pcbSnap.value("min_island_mm2", prefs.pcb_copper_min_island_mm2);
            auto* areaRow = new wxBoxSizer(wxHORIZONTAL);
            m_pcbIslandAreaInput = MakeSequoiaNumberInput(c3, wxString::Format(wxS("%.1f"), initAreaMm2), 62);
            auto* mm2Lbl = new wxStaticText(c3, wxID_ANY, wxString::FromUTF8("mm²"));
            mm2Lbl->SetForegroundColour(pal.textSecondary);
            m_islandEquivLbl = new wxStaticText(
                c3, wxID_ANY,
                wxString::Format(wxString::FromUTF8("(约 %.2f × %.2f mm)"),
                                 std::sqrt(std::max(0.1, initAreaMm2)), std::sqrt(std::max(0.1, initAreaMm2))));
            m_islandEquivLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.6));
            m_islandEquivLbl->SetForegroundColour(pal.textSecondary);
            areaRow->Add(m_islandEquivLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            areaRow->Add(m_pcbIslandAreaInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            areaRow->Add(mm2Lbl, 0, wxALIGN_CENTER_VERTICAL);
            m_pcbIslandAreaInput->Enable(initIslandMode == 1);
            m_pcbIslandSeg->SetOnChanged([this](int aIdx) {
                m_pcbIslandAreaInput->Enable(aIdx == 1);
            });
            m_pcbIslandAreaInput->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
                double a = 10.0;
                if (m_pcbIslandAreaInput->GetValue().ToDouble(&a) && a > 0.0)
                {
                    const double s = std::sqrt(a);
                    m_islandEquivLbl->SetLabel(wxString::Format(wxString::FromUTF8("(约 %.2f × %.2f mm)"), s, s));
                }
            });
            AddSettingRowWithSizer(c3, c3s, wxString::FromUTF8("最小保留铜岛面积阈值 (Min Island Area)"),
                                   wxString::FromUTF8("选择「小于面积阈值移除」时生效，低于该面积的死铜自动清理"), areaRow);

            auto* cornerRow = new wxBoxSizer(wxHORIZONTAL);
            m_pcbCornerStyleSeg = new MacSegmentedControl(
                c3, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("直角"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("倒角"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("圆角"), wxEmptyString}});
            m_pcbCornerStyleSeg->SetSegmentMetricsDip(52, 27);
            m_pcbCornerStyleSeg->SetAccentHighlight(true);
            m_pcbCornerStyleSeg->SetSelectedIndex(std::clamp(m_pcbSnap.value("corner_style", prefs.pcb_copper_corner_style), 0, 2));
            m_pcbCornerRadInput = MakeSequoiaNumberInput(
                c3, wxString::FromUTF8(lixteen::units::LengthText(m_pcbSnap.value("corner_radius_mm", prefs.pcb_copper_corner_rad_mm), false)), 56);
            cornerRow->Add(m_pcbCornerStyleSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            addMm(c3, cornerRow, "半径", m_pcbCornerRadInput);
            AddSettingRowWithSizer(c3, c3s, wxString::FromUTF8("铜皮外角平滑风格与半径"),
                                   wxString::FromUTF8("消除铜皮尖角酸阱，提升高速板与蚀刻良率"), cornerRow);

            page->FitInside();
            registerTab(2, sb, sbSz, "动态铜皮与焊盘连接", MacIconId::CopperZone, page);
        }

        // --- Tab 2.2: 布线、推挤与泪滴 (Illustrated!) ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("布线、推挤绕障与智能泪滴"),
                wxString::FromUTF8("图文直选交互式布线避障模式、智能泪滴加固、走线拐角与磁力吸附"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("交互式布线避障模式（图文直选）"), c1s);

            m_pcbPnsMode = prefs.pcb_pns_obstacle_mode;  // 0=Highlight, 1=Walkaround, 2=Shove
            auto* pnsGrid = new wxGridSizer(1, 3, FromDIP(8), FromDIP(10));
            auto makePnsCard = [&](int aMode, const char* aTitle, const char* aSub, const char* aTag) {
                auto* card = new SequoiaVisualChoiceCard(
                    c1, wxString::FromUTF8(aTitle), wxString::FromUTF8(aSub), wxString::FromUTF8(aTag), true,
                    [aMode](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                        const double y0 = r.y + r.height * 0.65, y1 = r.y + r.height * 0.30;
                        const double x0 = r.x + 12.0, x1 = r.GetRight() - 12.0;
                        const double cx = r.x + r.width * 0.5;
                        if (aMode == 2)
                        {
                            gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(239, 68, 68), 2.8).Cap(wxCAP_ROUND)));
                            wxPoint2DDouble p1[6] = {{x0, y0}, {cx - 22, y0}, {cx - 12, y0 - 12}, {cx + 12, y0 - 12}, {cx + 22, y0}, {x1, y0}};
                            gc.StrokeLines(6, p1);
                            gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(56, 189, 248), 2.2).Style(wxPENSTYLE_SHORT_DASH)));
                            wxPoint2DDouble p2[6] = {{x0, y1 + 8}, {cx - 24, y1 + 8}, {cx - 14, y1 - 6}, {cx + 14, y1 - 6}, {cx + 24, y1 + 8}, {x1, y1 + 8}};
                            gc.StrokeLines(6, p2);
                        }
                        else if (aMode == 1)
                        {
                            gc.SetPen(*wxTRANSPARENT_PEN);
                            gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(234, 179, 8))));
                            gc.DrawEllipse(cx - 9, r.y + r.height * 0.5 - 9, 18, 18);
                            gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(20, 25, 35))));
                            gc.DrawEllipse(cx - 4, r.y + r.height * 0.5 - 4, 8, 8);
                            gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(239, 68, 68), 2.8).Cap(wxCAP_ROUND)));
                            const double ym = r.y + r.height * 0.5;
                            wxPoint2DDouble p[6] = {{x0, ym}, {cx - 20, ym}, {cx - 12, ym - 16}, {cx + 12, ym - 16}, {cx + 20, ym}, {x1, ym}};
                            gc.StrokeLines(6, p);
                        }
                        else
                        {
                            const double ym = r.y + r.height * 0.5;
                            gc.SetPen(*wxTRANSPARENT_PEN);
                            gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(234, 179, 8))));
                            gc.DrawEllipse(cx - 9, ym - 9, 18, 18);
                            gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(239, 68, 68), 2.8)));
                            gc.StrokeLine(x0, ym, x1, ym);
                            gc.SetBrush(*wxTRANSPARENT_BRUSH);
                            gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(250, 204, 21), 2.0).Style(wxPENSTYLE_SHORT_DASH)));
                            gc.DrawEllipse(cx - 14, ym - 14, 28, 28);
                        }
                    });
                card->SetSelected(m_pcbPnsMode == aMode);
                m_pcbPnsCards.push_back({aMode, card});
                card->SetOnClick([this, aMode]() {
                    m_pcbPnsMode = aMode;
                    for (auto& [m, w] : m_pcbPnsCards) w->SetSelected(m == aMode);
                });
                pnsGrid->Add(card, 1, wxEXPAND);
            };
            makePnsCard(2, "推挤绕障", "Push & Shove 自动推开邻线与过孔", "推荐");
            makePnsCard(1, "仅绕障 (Walkaround)", "保持已有走线不动，新线贴边绕行", "");
            makePnsCard(0, "冲突高亮", "允许临时穿行并高亮标记 DRC 冲突", "");
            c1s->Add(pnsGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

            // Card 2: Teardrops & Corners/Magnetics
            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("智能泪滴（Teardrops）与拐角 / 磁力吸附"), c2s);
            m_pcbTeardrops = prefs.pcb_teardrops_default;

            auto* tdGrid = new wxGridSizer(1, 2, FromDIP(8), FromDIP(10));
            auto makeTdCard = [&](bool aEn, const char* aTitle, const char* aSub, const char* aTag) {
                auto* card = new SequoiaVisualChoiceCard(
                    c2, wxString::FromUTF8(aTitle), wxString::FromUTF8(aSub), wxString::FromUTF8(aTag), true,
                    [aEn](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                        const double cy = r.y + r.height * 0.5;
                        const double px = r.x + r.width * 0.68;
                        gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(239, 68, 68), 4.5)));
                        gc.StrokeLine(r.x + 18.0, cy, px - 6, cy);
                        if (aEn)
                        {
                            gc.SetPen(*wxTRANSPARENT_PEN);
                            gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(239, 68, 68))));
                            wxGraphicsPath td = gc.CreatePath();
                            td.MoveToPoint(px - 36, cy - 2.3);
                            td.AddQuadCurveToPoint(px - 16, cy - 3.5, px - 3, cy - 11.5);
                            td.AddLineToPoint(px - 3, cy + 11.5);
                            td.AddQuadCurveToPoint(px - 16, cy + 3.5, px - 36, cy + 2.3);
                            td.CloseSubpath();
                            gc.FillPath(td);
                        }
                        gc.SetPen(*wxTRANSPARENT_PEN);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(234, 179, 8))));
                        gc.DrawEllipse(px - 12, cy - 12, 24, 24);
                        gc.SetBrush(gc.CreateBrush(wxBrush(wxColour(20, 25, 35))));
                        gc.DrawEllipse(px - 5.5, cy - 5.5, 11, 11);
                    });
                card->SetSelected(m_pcbTeardrops == aEn);
                m_pcbTdCards.push_back({aEn, card});
                card->SetOnClick([this, aEn]() {
                    m_pcbTeardrops = aEn;
                    for (auto& [en, w] : m_pcbTdCards) w->SetSelected(en == aEn);
                });
                tdGrid->Add(card, 1, wxEXPAND);
            };
            makeTdCard(true, "布线默认启用智能泪滴", "过孔与细线焊盘平滑加固，防钻偏断铜", "防断线");
            makeTdCard(false, "常规直出（出图前统一加）", "布线过程不自动生成，定版后统一批量加", "");
            c2s->Add(tdGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

            auto* cornerLoopRow = new wxBoxSizer(wxHORIZONTAL);
            m_pcbPnsCornerSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("45° 斜角"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("平滑圆弧"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("90° 直角"), wxEmptyString}});
            m_pcbPnsCornerSeg->SetSegmentMetricsDip(68, 27);
            m_pcbPnsCornerSeg->SetAccentHighlight(true);
            m_pcbPnsCornerSeg->SetSelectedIndex(std::clamp(prefs.pcb_pns_corner_mode, 0, 2));
            m_swPcbRemoveLoops = new SequoiaToggleSwitch(c2, prefs.pcb_pns_remove_loops);
            auto* rlLbl = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8("自动删环"));
            rlLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
            rlLbl->SetForegroundColour(pal.textSecondary);
            cornerLoopRow->Add(m_pcbPnsCornerSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
            cornerLoopRow->Add(rlLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            cornerLoopRow->Add(m_swPcbRemoveLoops, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("走线拐角样式与自动删除冗余环路"), wxEmptyString, cornerLoopRow);

            auto* magRow = new wxBoxSizer(wxHORIZONTAL);
            m_pcbMagPadsSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("关闭"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("布线时吸附"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("始终吸附"), wxEmptyString}});
            m_pcbMagPadsSeg->SetSegmentMetricsDip(64, 27);
            m_pcbMagPadsSeg->SetAccentHighlight(true);
            m_pcbMagPadsSeg->SetSelectedIndex(std::clamp(m_pcbSnap.value("magnetic_pads", 1), 0, 2));
            m_pcbTrackDragSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("平移"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("45°推挤"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("自由拖"), wxEmptyString}});
            m_pcbTrackDragSeg->SetSegmentMetricsDip(58, 27);
            m_pcbTrackDragSeg->SetAccentHighlight(true);
            m_pcbTrackDragSeg->SetSelectedIndex(std::clamp(m_pcbSnap.value("track_drag_action", 1), 0, 2));
            magRow->Add(m_pcbMagPadsSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            magRow->Add(m_pcbTrackDragSeg, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("焊盘磁力吸附与走线直接拖拽模式"), wxEmptyString, magRow);

            m_swPcbCtrlHi = new SequoiaToggleSwitch(c2, m_pcbSnap.value("ctrl_click_highlight", true));
            m_swPcbEscHi  = new SequoiaToggleSwitch(c2, m_pcbSnap.value("esc_clears_highlight", true));
            auto* hiRow = new wxBoxSizer(wxHORIZONTAL);
            auto* l1 = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8("Ctrl+单击高亮网络"));
            l1->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
            l1->SetForegroundColour(pal.textSecondary);
            auto* l2 = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8("ESC 清高亮"));
            l2->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
            l2->SetForegroundColour(pal.textSecondary);
            hiRow->Add(l1, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            hiRow->Add(m_swPcbCtrlHi, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
            hiRow->Add(l2, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            hiRow->Add(m_swPcbEscHi, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("网络高亮快捷交互"), wxEmptyString, hiRow);

            page->FitInside();
            registerTab(2, sb, sbSz, "布线、推挤与泪滴", MacIconId::RouteTrack, page);
        }

        // --- Tab 2.3: 蛇形等长绕线 (Live Interactive Serpentine Engineering Diagram!) ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("蛇形线与等长绕线（单端 / 差分 / 相位补偿）"),
                wxString::FromUTF8("实时标注波幅 A、节距 S 与拐角样式，独立保存单端、差分对与差分相位补偿参数"),
                body);

            wxBoxSizer* c1s = nullptr;
            m_meanderProfSeg = new MacSegmentedControl(
                page, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("单端等长"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("差分对等长"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("差分相位补偿"), wxEmptyString}});
            m_meanderProfSeg->SetSegmentMetricsDip(78, 25);
            m_meanderProfSeg->SetAccentHighlight(true);
            m_meanderProfSeg->SetSelectedIndex(0);
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("绕线对象预设与实时几何标注图"), c1s, m_meanderProfSeg);

            m_meanderDiagram = new SequoiaLiveDiagramBox(
                c1, -1, 108, true,
                [this](wxDC& dc, wxGraphicsContext& gc, const wxSize& sz, const MacThemePalette&) {
                    const MeanderProfileUi& p = m_meander[m_activeMeanderIdx];
                    const double ampPx   = std::clamp(11.0 + p.maxA * 12.0, 13.0, 26.0);
                    const double pitchPx = std::clamp(26.0 + p.spacing * 34.0, 32.0, 68.0);
                    const double yMid    = p.singleSided ? (sz.y * 0.68) : (sz.y * 0.52);
                    const double xStart  = 42.0;
                    const double xEnd    = std::max(xStart + 120.0, sz.x - 18.0);
                    const int    cycles  = std::clamp(static_cast<int>((xEnd - xStart - 30.0) / pitchPx), 2, 7);

                    // Reference center dashed line
                    gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(51, 65, 85), 1.0).Style(wxPENSTYLE_SHORT_DASH)));
                    gc.StrokeLine(16.0, yMid, xEnd, yMid);

                    auto drawWave = [&](double aYOff, const wxColour& aCol, double aW) {
                        const double ym = yMid + aYOff;
                        const double halfP = pitchPx * 0.5;
                        const double cr = std::min(halfP * 0.45, ampPx * 0.45) * (std::clamp(p.radiusPct, 10, 100) / 100.0);
                        std::vector<wxPoint2DDouble> pts;
                        pts.emplace_back(16.0, ym);
                        pts.emplace_back(xStart, ym);
                        double x = xStart;
                        for (int i = 0; i < cycles; ++i)
                        {
                            const double topY = p.singleSided ? (ym - ampPx * 1.45) : (i % 2 == 0 ? ym - ampPx : ym + ampPx);
                            const double botY = p.singleSided ? ym : (i % 2 == 0 ? ym + ampPx : ym - ampPx);
                            pts.emplace_back(x, topY);
                            pts.emplace_back(x + halfP, topY);
                            pts.emplace_back(x + halfP, botY);
                            pts.emplace_back(x + pitchPx, botY);
                            x += pitchPx;
                        }
                        pts.emplace_back(x, ym);
                        pts.emplace_back(xEnd, ym);

                        wxGraphicsPath gp = gc.CreatePath();
                        gp.MoveToPoint(pts[0]);
                        for (size_t i = 1; i + 1 < pts.size(); ++i)
                        {
                            const auto& p0 = pts[i - 1], p1 = pts[i], p2 = pts[i + 1];
                            const double d1 = std::hypot(p1.m_x - p0.m_x, p1.m_y - p0.m_y);
                            const double d2 = std::hypot(p2.m_x - p1.m_x, p2.m_y - p1.m_y);
                            const double c  = std::min({cr, d1 * 0.42, d2 * 0.42});
                            if (c < 1.0)
                            {
                                gp.AddLineToPoint(p1);
                                continue;
                            }
                            const double ax = p1.m_x - ((p1.m_x - p0.m_x) / d1) * c;
                            const double ay = p1.m_y - ((p1.m_y - p0.m_y) / d1) * c;
                            const double bx = p1.m_x + ((p2.m_x - p1.m_x) / d2) * c;
                            const double by = p1.m_y + ((p2.m_y - p1.m_y) / d2) * c;
                            gp.AddLineToPoint(ax, ay);
                            if (p.rounded) gp.AddQuadCurveToPoint(p1.m_x, p1.m_y, bx, by);
                            else gp.AddLineToPoint(bx, by);
                        }
                        gp.AddLineToPoint(pts.back());
                        gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(aCol, aW).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                        gc.StrokePath(gp);
                    };

                    if (m_activeMeanderIdx == 1)
                    {
                        drawWave(7.5, wxColour(56, 189, 248), 2.3);
                    }
                    else if (m_activeMeanderIdx == 2)
                    {
                        gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(56, 189, 248), 2.3).Cap(wxCAP_ROUND)));
                        gc.StrokeLine(16.0, yMid + 14.0, xEnd, yMid + 14.0);
                    }
                    drawWave(0.0, wxColour(239, 68, 68), 2.7);

                    // Dimension bar A (green)
                    const double topPeakY = p.singleSided ? (yMid - ampPx * 1.45) : (yMid - ampPx);
                    gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(34, 197, 94), 1.4)));
                    gc.StrokeLine(24.0, topPeakY, 24.0, yMid);
                    gc.StrokeLine(20.0, topPeakY, 28.0, topPeakY);
                    gc.StrokeLine(20.0, yMid, 28.0, yMid);

                    // Dimension bar S (yellow)
                    const double xS1 = xStart + pitchPx;
                    const double xS2 = xStart + pitchPx * 2.0;
                    gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(250, 204, 21), 1.4)));
                    gc.StrokeLine(xS1, 14.0, xS2, 14.0);
                    gc.StrokeLine(xS1, 10.0, xS1, 18.0);
                    gc.StrokeLine(xS2, 10.0, xS2, 18.0);

                    const wxFont df = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.0);
                    gc.SetFont(df, wxColour(74, 222, 128));
                    gc.DrawText(wxS("A"), 8.0, (topPeakY + yMid) * 0.5 - 6.0);
                    gc.SetFont(df, wxColour(253, 224, 71));
                    gc.DrawText(wxString::Format(wxS("S=%.2fmm"), p.spacing), xS1 + 4.0, 2.0);

                    const char* profNames[3] = {"单端等长绕线", "差分对等长绕线", "差分对内相位补偿"};
                    const wxString legend = wxString::Format(
                        wxString::FromUTF8("%s · A:%.2f~%.2fmm · R:%d%%"),
                        wxString::FromUTF8(profNames[m_activeMeanderIdx]), p.minA, p.maxA, p.radiusPct);
                    gc.SetFont(df, wxColour(203, 213, 225));
                    double lw = 0, lh = 0;
                    gc.GetTextExtent(legend, &lw, &lh);
                    gc.DrawText(legend, std::max(8.0, sz.x - lw - 12.0), 4.0);
                });
            c1s->Add(m_meanderDiagram, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

            // 2 Illustrated Corner Style Cards
            auto* mCornerGrid = new wxGridSizer(1, 2, FromDIP(8), FromDIP(10));
            auto makeMC = [&](bool aRounded, const char* aTitle, const char* aSub, const char* aTag) {
                auto* card = new SequoiaVisualChoiceCard(
                    c1, wxString::FromUTF8(aTitle), wxString::FromUTF8(aSub), wxString::FromUTF8(aTag), true,
                    [aRounded](wxGraphicsContext& gc, const wxRect& r, const MacThemePalette&) {
                        const double yb = r.y + r.height * 0.72, yt = r.y + r.height * 0.24;
                        gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(wxColour(239, 68, 68), 2.5).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                        wxGraphicsPath gp = gc.CreatePath();
                        const double x0 = r.x + 14, dx = (r.width - 28) / 5.0;
                        gp.MoveToPoint(x0, yb);
                        for (int i = 0; i < 2; ++i)
                        {
                            const double xa = x0 + dx * (i * 2 + 0.6);
                            const double xb = xa + dx;
                            if (aRounded)
                            {
                                gp.AddLineToPoint(xa - 5, yb);
                                gp.AddQuadCurveToPoint(xa, yb, xa, yb - 5);
                                gp.AddLineToPoint(xa, yt + 5);
                                gp.AddQuadCurveToPoint(xa, yt, xa + 5, yt);
                                gp.AddLineToPoint(xb - 5, yt);
                                gp.AddQuadCurveToPoint(xb, yt, xb, yt + 5);
                                gp.AddLineToPoint(xb, yb - 5);
                                gp.AddQuadCurveToPoint(xb, yb, xb + 5, yb);
                            }
                            else
                            {
                                gp.AddLineToPoint(xa - 4, yb);
                                gp.AddLineToPoint(xa, yb - 4);
                                gp.AddLineToPoint(xa, yt + 4);
                                gp.AddLineToPoint(xa + 4, yt);
                                gp.AddLineToPoint(xb - 4, yt);
                                gp.AddLineToPoint(xb, yt + 4);
                                gp.AddLineToPoint(xb, yb - 4);
                                gp.AddLineToPoint(xb + 4, yb);
                            }
                        }
                        gp.AddLineToPoint(r.GetRight() - 14, yb);
                        gc.StrokePath(gp);
                    });
                card->SetSelected(m_meander[0].rounded == aRounded);
                m_meanderCornerCards.push_back({aRounded, card});
                card->SetOnClick([this, aRounded]() {
                    m_meander[m_activeMeanderIdx].rounded = aRounded;
                    for (auto& [r, w] : m_meanderCornerCards) w->SetSelected(r == aRounded);
                    m_meanderDiagram->Refresh(false);
                });
                mCornerGrid->Add(card, 1, wxEXPAND);
            };
            makeMC(true, "圆弧蛇形 (Rounded)", "拐角阻抗连续辐射小，适合 DDR / PCIe / MIPI", "高速推荐");
            makeMC(false, "45° 斜角蛇形 (Chamfered)", "经典折线斜角紧凑绕线，适合常规并行总线", "");
            c1s->Add(mCornerGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

            // Card 2: Numeric Meander Params
            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("几何参数（波幅 A · 节距 S · 拐角占比 · 绕线侧）"), c2s);

            auto* ampRow = new wxBoxSizer(wxHORIZONTAL);
            m_mMinAInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%.2f"), m_meander[0].minA), 58);
            m_mMaxAInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%.2f"), m_meander[0].maxA), 58);
            auto addMUnit = [&](wxSizer* s, const char* l, wxTextCtrl* tc, const char* u) {
                auto* a = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(l));
                a->SetForegroundColour(pal.textSecondary);
                auto* b = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(u));
                b->SetForegroundColour(pal.textSecondary);
                s->Add(a, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                s->Add(tc, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
                s->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
            };
            addMUnit(ampRow, "最小 A", m_mMinAInput, "mm");
            addMUnit(ampRow, "最大 A", m_mMaxAInput, "mm");
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("波幅范围（最小波幅 A_min / 最大波幅 A_max）"),
                                   wxString::FromUTF8("限制蛇形凸起高度上下限"), ampRow, false);

            auto* spRow = new wxBoxSizer(wxHORIZONTAL);
            m_mSpacingInput   = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%.2f"), m_meander[0].spacing), 58);
            m_mRadiusPctInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%d"), m_meander[0].radiusPct), 52);
            addMUnit(spRow, "节距 S", m_mSpacingInput, "mm");
            addMUnit(spRow, "拐角", m_mRadiusPctInput, "%");
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("蛇形节距 S（推荐 ≥ 3W 抑制串扰）与拐角占比"),
                                   wxEmptyString, spRow);

            auto* sideRow = new wxBoxSizer(wxHORIZONTAL);
            m_mSideSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("双向对称"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("单侧绕线"), wxEmptyString}});
            m_mSideSeg->SetSegmentMetricsDip(76, 27);
            m_mSideSeg->SetAccentHighlight(true);
            m_mSideSeg->SetSelectedIndex(m_meander[0].singleSided ? 1 : 0);
            m_mStepInput = MakeSequoiaNumberInput(c2, wxString::Format(wxS("%.2f"), m_meander[0].step), 54);
            sideRow->Add(m_mSideSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
            addMUnit(sideRow, "步进", m_mStepInput, "mm");
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("绕线扩展方向与调节步进"),
                                   wxString::FromUTF8("贴近板边或芯片通道时可选单侧扩展"), sideRow);

            auto syncMeanderControls = [this]() {
                const MeanderProfileUi& p = m_meander[m_activeMeanderIdx];
                m_mMinAInput->ChangeValue(wxString::Format(wxS("%.2f"), p.minA));
                m_mMaxAInput->ChangeValue(wxString::Format(wxS("%.2f"), p.maxA));
                m_mSpacingInput->ChangeValue(wxString::Format(wxS("%.2f"), p.spacing));
                m_mRadiusPctInput->ChangeValue(wxString::Format(wxS("%d"), p.radiusPct));
                m_mStepInput->ChangeValue(wxString::Format(wxS("%.2f"), p.step));
                m_mSideSeg->SetSelectedIndex(p.singleSided ? 1 : 0);
                for (auto& [r, w] : m_meanderCornerCards) w->SetSelected(r == p.rounded);
                m_meanderDiagram->Refresh(false);
            };
            auto captureMeanderInputs = [this]() {
                auto& p = m_meander[m_activeMeanderIdx];
                double v = 0.0;
                if (m_mMinAInput->GetValue().ToDouble(&v)) p.minA = std::clamp(v, 0.05, 15.0);
                if (m_mMaxAInput->GetValue().ToDouble(&v)) p.maxA = std::clamp(v, p.minA, 30.0);
                if (m_mSpacingInput->GetValue().ToDouble(&v)) p.spacing = std::clamp(v, 0.05, 15.0);
                if (m_mRadiusPctInput->GetValue().ToDouble(&v)) p.radiusPct = std::clamp(static_cast<int>(std::lround(v)), 10, 100);
                if (m_mStepInput->GetValue().ToDouble(&v)) p.step = std::clamp(v, 0.01, 5.0);
                m_meanderDiagram->Refresh(false);
            };
            m_meanderProfSeg->SetOnChanged([this, syncMeanderControls](int aIdx) {
                m_activeMeanderIdx = std::clamp(aIdx, 0, 2);
                syncMeanderControls();
            });
            m_mSideSeg->SetOnChanged([this](int aIdx) {
                m_meander[m_activeMeanderIdx].singleSided = (aIdx == 1);
                m_meanderDiagram->Refresh(false);
            });
            m_mMinAInput->Bind(wxEVT_TEXT, [captureMeanderInputs](wxCommandEvent&) { captureMeanderInputs(); });
            m_mMaxAInput->Bind(wxEVT_TEXT, [captureMeanderInputs](wxCommandEvent&) { captureMeanderInputs(); });
            m_mSpacingInput->Bind(wxEVT_TEXT, [captureMeanderInputs](wxCommandEvent&) { captureMeanderInputs(); });
            m_mRadiusPctInput->Bind(wxEVT_TEXT, [captureMeanderInputs](wxCommandEvent&) { captureMeanderInputs(); });
            m_mStepInput->Bind(wxEVT_TEXT, [captureMeanderInputs](wxCommandEvent&) { captureMeanderInputs(); });

            page->FitInside();
            registerTab(2, sb, sbSz, "蛇形等长绕线", MacIconId::DiffPair, page);
        }

        // --- Tab 2.4: 显示与全局透明度 ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("PCB 显示与全局默认透明度"),
                wxString::FromUTF8("新建板与导入板统一应用量化百分比透明度，支持同步覆盖已打开板卡"),
                body);

            wxBoxSizer* c1s = nullptr;
            m_swPcbOverrideOp = new SequoiaToggleSwitch(page, m_pcbSnap.value("override_all_opacity", false));
            auto* ovWrap = new wxPanel(page, wxID_ANY);
            ovWrap->SetBackgroundColour(pal.cardBg);
            auto* ovSz = new wxBoxSizer(wxHORIZONTAL);
            auto* ovLbl = new wxStaticText(ovWrap, wxID_ANY, wxString::FromUTF8("覆盖已打开板卡"));
            ovLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
            ovLbl->SetForegroundColour(pal.textSecondary);
            m_swPcbOverrideOp->Reparent(ovWrap);
            ovSz->Add(ovLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            ovSz->Add(m_swPcbOverrideOp, 0, wxALIGN_CENTER_VERTICAL);
            ovWrap->SetSizer(ovSz);
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("全局对象透明度（默认走线/过孔/焊盘 5%，填充/图片 40%）"), c1s, ovWrap);

            auto* opGrid = new wxGridSizer(3, 2, FromDIP(8), FromDIP(14));
            struct OpSpec { const char* title; const char* key; int defPct; };
            const OpSpec specs[6] = {
                {"走线透明度", "op_track_pct", 5},
                {"过孔透明度", "op_via_pct", 5},
                {"焊盘透明度", "op_pad_pct", 5},
                {"铜皮填充透明度", "op_zone_pct", 40},
                {"填充形状透明度", "op_shape_pct", 40},
                {"参考图片透明度", "op_image_pct", 40},
            };
            for (int i = 0; i < 6; ++i)
            {
                const int val = std::clamp(m_pcbSnap.value(specs[i].key, specs[i].defPct), 0, 90);
                auto* cell = new wxPanel(c1, wxID_ANY);
                cell->SetBackgroundColour(pal.surfaceBg);
                auto* cs = new wxBoxSizer(wxVERTICAL);
                auto* hr = new wxBoxSizer(wxHORIZONTAL);
                auto* l1 = new wxStaticText(cell, wxID_ANY, wxString::FromUTF8(specs[i].title));
                l1->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -1.0));
                l1->SetForegroundColour(pal.textPrimary);
                auto* vl = new wxStaticText(cell, wxID_ANY, wxString::Format(wxS("%d%%"), val));
                vl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
                vl->SetForegroundColour(pal.accent);
                hr->Add(l1, 1, wxALIGN_CENTER_VERTICAL);
                hr->Add(vl, 0, wxALIGN_CENTER_VERTICAL);
                cs->Add(hr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

                auto* sl = new wxSlider(cell, wxID_ANY, val, 0, 90, wxDefaultPosition, wxDefaultSize, wxSL_HORIZONTAL);
                sl->SetBackgroundColour(pal.surfaceBg);
                sl->Bind(wxEVT_SLIDER, [vl, sl](wxCommandEvent&) {
                    vl->SetLabel(wxString::Format(wxS("%d%%"), sl->GetValue()));
                });
                cs->Add(sl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
                cell->SetSizer(cs);
                opGrid->Add(cell, 1, wxEXPAND);
                m_pcbOpSliders[i] = sl;
            }
            c1s->Add(opGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("网络名称、间距轮廓与飞线"), c2s);

            m_pcbNetNamesSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("不显示"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("仅焊盘"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("仅走线"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("焊盘与走线"), wxEmptyString}});
            m_pcbNetNamesSeg->SetSegmentMetricsDip(66, 27);
            m_pcbNetNamesSeg->SetAccentHighlight(true);
            m_pcbNetNamesSeg->SetSelectedIndex(std::clamp(m_pcbSnap.value("net_names", 3), 0, 3));
            AddSettingRow(c2, c2s, wxString::FromUTF8("网络名称显示范围"), wxEmptyString, m_pcbNetNamesSeg, false);

            m_pcbClrModeSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("关闭"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("布线/拖拽时显示"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("始终显示"), wxEmptyString}});
            m_pcbClrModeSeg->SetSegmentMetricsDip(86, 27);
            m_pcbClrModeSeg->SetAccentHighlight(true);
            const int clrRaw = m_pcbSnap.value("track_clearance_mode", 3);
            m_pcbClrModeSeg->SetSelectedIndex(clrRaw == 0 ? 0 : (clrRaw >= 4 ? 2 : 1));
            AddSettingRow(c2, c2s, wxString::FromUTF8("走线安全间距轮廓"), wxEmptyString, m_pcbClrModeSeg);

            m_swPcbCurvedRats = new SequoiaToggleSwitch(c2, m_pcbSnap.value("curved_ratsnest", false));
            m_swPcbPadNums    = new SequoiaToggleSwitch(c2, m_pcbSnap.value("pad_numbers", true));
            m_swPcbLive3d     = new SequoiaToggleSwitch(c2, m_pcbSnap.value("live_3d_refresh", true));
            auto* dispRow = new wxBoxSizer(wxHORIZONTAL);
            auto addDP = [&](const char* aL, SequoiaToggleSwitch* aSw) {
                auto* t = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8(aL));
                t->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
                t->SetForegroundColour(pal.textSecondary);
                dispRow->Add(t, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                dispRow->Add(aSw, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
            };
            addDP("曲线飞线", m_swPcbCurvedRats);
            addDP("焊盘编号", m_swPcbPadNums);
            addDP("3D实时同步", m_swPcbLive3d);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("飞线与 3D 联动开关"), wxEmptyString, dispRow);

            page->FitInside();
            registerTab(2, sb, sbSz, "显示与全局透明度", MacIconId::Appearance, page);
        }

        // --- Tab 2.5: 栅格、原点与轴向 ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("PCB 栅格、坐标原点与轴向"),
                wxString::FromUTF8("配置 PCB 背景栅格样式、参考零点与 Y 轴朝向"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("PCB 背景栅格"), c1s);
            m_swPcbGridShow = new SequoiaToggleSwitch(c1, m_pcbSnap.value("grid_show", true));
            AddSettingRow(c1, c1s, wxString::FromUTF8("显示 PCB 背景栅格"), wxEmptyString, m_swPcbGridShow, false);

            m_pcbGridStyleSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("点状"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("线状"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("小十字"), wxEmptyString}});
            m_pcbGridStyleSeg->SetSegmentMetricsDip(68, 27);
            m_pcbGridStyleSeg->SetAccentHighlight(true);
            m_pcbGridStyleSeg->SetSelectedIndex(std::clamp(m_pcbSnap.value("grid_style", 0), 0, 2));
            AddSettingRow(c1, c1s, wxString::FromUTF8("栅格视觉样式"), wxEmptyString, m_pcbGridStyleSeg);

            auto* btnPcbGrid = new MacToolbarButton(c1, wxID_ANY, wxString::FromUTF8("自定义 PCB 栅格 (Shift+G)..."),
                                                    MacIconId::GridUnit, MacButtonVariant::Capsule);
            btnPcbGrid->SetMinHeightDip(28);
            btnPcbGrid->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_host) m_host->OpenQuickGridPropertiesDialog(FRAME_PCB_EDITOR);
            });
            AddSettingRow(c1, c1s, wxString::FromUTF8("常用栅格与自定义步进"),
                          wxString::FromUTF8("推荐 0.5 mm 粗布局、0.1 mm 精细扇出走线"), btnPcbGrid);

            wxBoxSizer* c2s = nullptr;
            auto* c2 = AddSettingsCard(page, body, wxString::FromUTF8("坐标读数原点与轴向"), c2s);
            m_pcbOriginSeg = new MacSegmentedControl(
                c2, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("页面原点"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("钻孔辅助原点"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("栅格原点"), wxEmptyString}});
            m_pcbOriginSeg->SetSegmentMetricsDip(86, 27);
            m_pcbOriginSeg->SetAccentHighlight(true);
            m_pcbOriginSeg->SetSelectedIndex(std::clamp(m_pcbSnap.value("display_origin", 0), 0, 2));
            AddSettingRow(c2, c2s, wxString::FromUTF8("显示坐标参考原点"),
                          wxString::FromUTF8("决定状态栏 X/Y 与精准坐标移动指令的参考零点"), m_pcbOriginSeg, false);

            m_swPcbInvertY = new SequoiaToggleSwitch(c2, m_pcbSnap.value("invert_y_axis", false));
            m_swPcbPolar   = new SequoiaToggleSwitch(c2, m_pcbSnap.value("polar_coords", false));
            auto* axRow = new wxBoxSizer(wxHORIZONTAL);
            auto* yl = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8("Y 轴向上递增"));
            yl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
            yl->SetForegroundColour(pal.textSecondary);
            auto* pl = new wxStaticText(c2, wxID_ANY, wxString::FromUTF8("极坐标"));
            pl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
            pl->SetForegroundColour(pal.textSecondary);
            axRow->Add(yl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            axRow->Add(m_swPcbInvertY, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
            axRow->Add(pl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            axRow->Add(m_swPcbPolar, 0, wxALIGN_CENTER_VERTICAL);
            AddSettingRowWithSizer(c2, c2s, wxString::FromUTF8("坐标轴向与极坐标显示"), wxEmptyString, axRow);

            page->FitInside();
            registerTab(2, sb, sbSz, "栅格、原点与轴向", MacIconId::GridUnit, page);
        }

        // --- Tab 2.6: 图层配色方案 ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("PCB 图层配色方案"),
                wxString::FromUTF8("一键切换 PCB 渲染配色主题，立即刷新当前画布"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("PCB 配色预设"), c1s);

            m_pcbColorSeg = new MacSegmentedControl(
                c1, wxID_ANY,
                {{MacIconId::None, wxString::FromUTF8("Lixteen 浅色高对比"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("Lixteen 专业暗色"), wxEmptyString},
                 {MacIconId::None, wxString::FromUTF8("护眼柔和"), wxEmptyString}});
            m_pcbColorSeg->SetSegmentMetricsDip(102, 28);
            m_pcbColorSeg->SetAccentHighlight(true);
            const std::string curPcbCol = m_pcbSnap.value("color_theme", prefs.color_theme);
            int pcIdx = 0;
            if (curPcbCol.find("dark") != std::string::npos) pcIdx = 1;
            else if (curPcbCol.find("eyecare") != std::string::npos) pcIdx = 2;
            m_pcbColorSeg->SetSelectedIndex(pcIdx);
            AddSettingRow(c1, c1s, wxString::FromUTF8("当前 PCB 配色主题"),
                          wxString::FromUTF8("控制铜层、丝印、焊盘、阻焊与板框层的默认色彩方案"),
                          m_pcbColorSeg, false);

            page->FitInside();
            registerTab(2, sb, sbSz, "图层配色方案", MacIconId::LayersStack, page);
        }

        addSidebarGroupLabel(sb, sbSz, "3D 视图", true);

        // --- Tab 2.7: 3D 视图与渲染 ---
        {
            wxBoxSizer* body = nullptr;
            auto* page = MakeSettingsScrollPage(
                m_pageBook, wxString::FromUTF8("3D 视图性能与交互"),
                wxString::FromUTF8("3D 显存自动挂起、左键自由视角旋转与实时 3D 联动"),
                body);

            wxBoxSizer* c1s = nullptr;
            auto* c1 = AddSettingsCard(page, body, wxString::FromUTF8("3D 视图性能与交互体验"), c1s);
            m_swPcb3dSuspend = new SequoiaToggleSwitch(c1, prefs.pcb_3d_suspend_on_2d);
            AddSettingRow(c1, c1s, wxString::FromUTF8("切回 2D 视图时自动挂起 3D 渲染释放显存"),
                          wxString::FromUTF8("大幅降低大板内存占用，再次按 Alt+3 秒速唤醒上次视角"),
                          m_swPcb3dSuspend, false);

            m_swPcb3dOrbit = new SequoiaToggleSwitch(c1, prefs.pcb_3d_left_orbit);
            AddSettingRow(c1, c1s, wxString::FromUTF8("3D 视图支持鼠标左键自由旋转视角"),
                          wxString::FromUTF8("滚轮平滑缩放，中键/右键平移板卡"), m_swPcb3dOrbit);

            page->FitInside();
            registerTab(2, sb, sbSz, "3D 视图与渲染", MacIconId::View3D, page);
        }
    }

    // ==================== PERSIST & APPLY ALL SETTINGS LIVE ====================
    void applyAllSettings()
    {
        auto readDouble = [](wxTextCtrl* tc, double aFallback) -> double {
            double v = aFallback;
            if (tc && tc->GetValue().ToDouble(&v)) return v;
            return aFallback;
        };
        auto readInt = [](wxTextCtrl* tc, int aFallback) -> int {
            long v = aFallback;
            if (tc && tc->GetValue().ToLong(&v)) return static_cast<int>(v);
            return aFallback;
        };

        // If the user is currently on the Account page and just manually pulled cloud settings
        // into local disk, avoid overwriting those freshly pulled preferences with pre-pull controls
        // from other unedited tabs when clicking "保存并应用".
        if (m_cloudPulledInDialog && m_scope == SettingsCenterScope::Common && m_activeLocalTab[0] == 0)
        {
            if (m_cloudAccountPanel)
            {
                m_cloudAccountPanel->SaveSyncSettingsFromControls();
            }
            return;
        }

        // 1. Apply COMMON_SETTINGS (only read controls from tabs that were actually built!)
        if (COMMON_SETTINGS* cfg = PgmOrNull() ? Pgm().GetCommonSettings() : nullptr)
        {
            if (m_swBackupEnable)
            {
                cfg->m_Backup.enabled = m_swBackupEnable->GetValue();
                cfg->m_Backup.format  = (m_backupFmtSeg->GetSelectedIndex() == 1) ? BACKUP_FORMAT::ZIP : BACKUP_FORMAT::INCREMENTAL;
                cfg->m_Backup.location = (m_backupLocSeg->GetSelectedIndex() == 1) ? BACKUP_LOCATION::USER_DIR : BACKUP_LOCATION::PROJECT_DIR;
                const int maxMb = std::max(0, readInt(m_backupMaxMbInput, 100));
                cfg->m_Backup.limit_total_size = static_cast<unsigned long long>(maxMb) * 1024ULL * 1024ULL;
            }

            if (m_iconSizeSeg && m_rendererSeg && m_aaSeg)
            {
                static constexpr int kIcoSizes[3] = {16, 24, 32};
                cfg->m_Appearance.toolbar_icon_size = kIcoSizes[std::clamp(m_iconSizeSeg->GetSelectedIndex(), 0, 2)];
                const int ppi = std::clamp(readInt(m_ppiInput, 96), 50, 400);
                cfg->m_Appearance.zoom_correction_factor = static_cast<double>(ppi) / 96.0;
                cfg->m_Graphics.canvas_type = (m_rendererSeg->GetSelectedIndex() == 1)
                                                  ? EDA_DRAW_PANEL_GAL::GAL_TYPE_CAIRO
                                                  : EDA_DRAW_PANEL_GAL::GAL_TYPE_OPENGL;
                cfg->m_Graphics.aa_mode = std::clamp(m_aaSeg->GetSelectedIndex(), 0, 2);
                cfg->m_Appearance.hicontrast_dimming_factor =
                    std::clamp(readInt(m_dimInput, 80), 20, 95) / 100.0;
                cfg->m_Appearance.use_icons_in_menus  = m_swMenuIcons->GetValue();
                cfg->m_Appearance.show_scrollbars     = m_swScrollbars->GetValue();
                cfg->m_Appearance.grid_striping       = m_swGridStripe->GetValue();
                cfg->m_Appearance.use_custom_cursors  = !m_swSysCursor->GetValue();
            }

            // Mouse & Wheel
            if (m_wheelModeSeg)
            {
                if (m_wheelModeSeg->GetSelectedIndex() == 0)
                {
                    cfg->m_Input.scroll_modifier_zoom  = WXK_CONTROL;
                    cfg->m_Input.scroll_modifier_pan_v = 0;
                    cfg->m_Input.scroll_modifier_pan_h = WXK_SHIFT;
                }
                else
                {
                    cfg->m_Input.scroll_modifier_zoom  = 0;
                    cfg->m_Input.scroll_modifier_pan_v = WXK_SHIFT;
                    cfg->m_Input.scroll_modifier_pan_h = WXK_CONTROL;
                }
                const int ld = m_leftDragSeg->GetSelectedIndex();
                cfg->m_Input.drag_left = (ld == 0) ? MOUSE_DRAG_ACTION::SELECT
                                       : (ld == 1 ? MOUSE_DRAG_ACTION::DRAG_SELECTED : MOUSE_DRAG_ACTION::DRAG_ANY);
                const int rd = m_rightDragSeg->GetSelectedIndex();
                cfg->m_Input.drag_right = (rd == 1) ? MOUSE_DRAG_ACTION::ZOOM
                                        : (rd == 2 ? MOUSE_DRAG_ACTION::NONE : MOUSE_DRAG_ACTION::PAN);
                if (m_host)
                {
                    m_host->MutableUiPreferences().ad_right_drag_pan = (rd == 0);
                }
                cfg->m_Input.center_on_zoom       = m_swZoomCenter->GetValue();
                cfg->m_Input.auto_pan             = m_swAutoPan->GetValue();
                cfg->m_Input.zoom_acceleration    = m_swZoomAccel->GetValue();
                cfg->m_Input.horizontal_pan       = m_swHorizPan->GetValue();
                cfg->m_Input.warp_mouse_on_move   = m_swWarpMouse->GetValue();
                if (m_swFullTextBoxPick && m_host)
                {
                    auto snapCfg = LixteenGetSnapConfig();
                    if (snapCfg.full_text_box_pick != m_swFullTextBoxPick->GetValue())
                    {
                        snapCfg.full_text_box_pick = m_swFullTextBoxPick->GetValue();
                        m_host->ApplyAndPersistSnapConfig(snapCfg, false);
                    }
                }
                cfg->m_Input.immediate_actions    = !m_swSelectFirst->GetValue();
                cfg->m_Input.hotkey_feedback      = m_swHotkeyToast->GetValue();
                cfg->m_Input.focus_follow_sch_pcb = m_swFocusFollow->GetValue();
            }

            // Session & External Tools
            if (m_swRememberFiles)
            {
                cfg->m_Session.remember_open_files = m_swRememberFiles->GetValue();
                cfg->m_System.file_history_size    = std::clamp(readInt(m_historySizeInput, 12), 3, 30);
                Pgm().ForceSystemPdfBrowser(m_pdfModeSeg->GetSelectedIndex() == 0);
                Pgm().SetPdfBrowserName(m_pdfPathInput->GetValue());
                Pgm().WritePdfBrowserInfos();
                Pgm().SetTextEditor(m_textEditorInput->GetValue());
            }

            // Git & IPC API & Maintenance
            if (m_swGitEnable)
            {
                cfg->m_Git.enableGit        = m_swGitEnable->GetValue();
                cfg->m_Git.updatInterval    = std::clamp(readInt(m_gitIntervalInput, 5), 2, 120);
                cfg->m_Git.useDefaultAuthor = m_swGitDefaultAuthor->GetValue();
                cfg->m_Git.authorName       = m_gitAuthorInput->GetValue();
                cfg->m_Git.authorEmail      = m_gitEmailInput->GetValue();
                cfg->m_Api.enable_server    = m_swApiEnable->GetValue();
                cfg->m_Api.python_interpreter = m_pythonPathInput->GetValue();
            }
            if (m_clear3dDaysInput)
            {
                cfg->m_System.clear_3d_cache_interval = std::max(0, readInt(m_clear3dDaysInput, 30));
            }

            Pgm().GetSettingsManager().Save(cfg);
        }

        // 2. Apply LixteenUiPreferences + Auto-Save Timer + Theme + Language/Font + AI Config
        if (m_host)
        {
            auto& prefs = m_host->MutableUiPreferences();
            if (m_swAutoSave)
            {
                static constexpr int kMins[5] = {1, 3, 5, 10, 15};
                prefs.auto_save_enabled        = m_swAutoSave->GetValue();
                prefs.auto_save_interval_min   = kMins[std::clamp(m_autoSaveIntervalSeg->GetSelectedIndex(), 0, 4)];
                prefs.auto_save_on_deactivate  = m_swAutoSaveDeact->GetValue();
                prefs.auto_save_use_custom_dir = (m_autoSaveLocSeg->GetSelectedIndex() == 1);
                prefs.auto_save_custom_dir     = std::string(m_autoSaveDirInput->GetValue().ToUTF8());
                prefs.auto_save_keep_count     = std::clamp(readInt(m_autoSaveKeepInput, 10), 1, 100);
            }

            if (m_themeSeg && m_langSeg)
            {
                static constexpr const char* kLangs[4] = {"zh_CN", "en_GB", "zh_TW", "system"};
                prefs.ui_language = kLangs[std::clamp(m_langSeg->GetSelectedIndex(), 0, 3)];
                static constexpr const char* kUiFonts[3] = {"Resource Han Rounded CN", "Sarasa UI SC", "Microsoft YaHei UI"};
                prefs.ui_font_family = kUiFonts[std::clamp(m_uiFontSeg->GetSelectedIndex(), 0, 2)];

                static constexpr double kScalePts[4] = {10.5, 11.5, 12.5, 13.5};
                const int scIdx = std::clamp(m_uiScaleSeg->GetSelectedIndex(), 0, 3);
                prefs.ui_font_pt     = kScalePts[scIdx];
                prefs.ui_font_custom = (scIdx != 1);

                static constexpr const char* kCanvasFonts[5] = {
                    "Times New Roman", "Sarasa UI SC", "Resource Han Rounded CN", "Microsoft YaHei", "Arial"};
                const int cfSel = m_canvasFontSeg->GetSelectedIndex();
                if (cfSel >= 0 && cfSel < 5)
                    prefs.canvas_font = kCanvasFonts[cfSel];

                static constexpr const char* kPcbSilkFonts[4] = {
                    "KiCad Font", "Resource Han Rounded CN", "Sarasa UI SC", "Arial"};
                if (m_pcbSilkFontSeg)
                {
                    const int sfSel = m_pcbSilkFontSeg->GetSelectedIndex();
                    if (sfSel >= 0 && sfSel < 4)
                    {
                        const std::string chosenSilk = kPcbSilkFonts[sfSel];
                        KIFONT::FONT::SetPreferredPcbSilkFontName(wxString::FromUTF8(chosenSilk));
                        SavePersistedPcbSilkFont(chosenSilk);
                    }
                }

                static constexpr const char* kCjkFallbacks[3] = {
                    "Sarasa UI SC", "Resource Han Rounded CN", "Microsoft YaHei"};
                if (m_cjkFallbackSeg)
                {
                    const int fbSel = m_cjkFallbackSeg->GetSelectedIndex();
                    if (fbSel >= 0 && fbSel < 3)
                        prefs.cjk_fallback_font = kCjkFallbacks[fbSel];
                }

                const int tmIdx = std::clamp(m_themeSeg->GetSelectedIndex(), 0, 2);
                const LIXTEEN_THEME_MODE nextMode = (tmIdx == 1) ? LIXTEEN_THEME_MODE::DARK
                                                  : (tmIdx == 2 ? LIXTEEN_THEME_MODE::EYECARE : LIXTEEN_THEME_MODE::LIGHT);
                prefs.theme_mode = LixteenThemeModeKey(nextMode);
                prefs.dark_ui    = (nextMode == LIXTEEN_THEME_MODE::DARK);
                prefs.color_theme =
                    (nextMode == LIXTEEN_THEME_MODE::DARK)
                        ? std::string(COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_DARK)
                        : (nextMode == LIXTEEN_THEME_MODE::EYECARE
                               ? std::string(COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_EYECARE)
                               : std::string(COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT));

                // Persist explicit renderer / AA choice via CUSTOM graphics profile so ApplyUiPreferences
                // and restarts honor the user's exact selection instead of reverting to AUTO!
                if (m_rendererSeg && m_aaSeg)
                {
                    const int chosenCanvas = (m_rendererSeg->GetSelectedIndex() == 1)
                                                 ? EDA_DRAW_PANEL_GAL::GAL_TYPE_CAIRO
                                                 : EDA_DRAW_PANEL_GAL::GAL_TYPE_OPENGL;
                    const int chosenAa = std::clamp(m_aaSeg->GetSelectedIndex(), 0, 2);
                    if (chosenCanvas != m_initCanvasType || chosenAa != m_initAaMode ||
                        prefs.graphics_perf_mode == "custom")
                    {
                        prefs.graphics_perf_mode = LixteenGraphicsPerfModeKey(LIXTEEN_GRAPHICS_PERF_MODE::CUSTOM);
                        prefs.custom_canvas_type = chosenCanvas;
                        prefs.custom_aa_mode     = chosenAa;
                        LixteenSetCustomGraphicsOverride(chosenCanvas, chosenAa);
                        LixteenSetGraphicsPerfMode(LIXTEEN_GRAPHICS_PERF_MODE::CUSTOM);
                    }
                }
            }

            if (m_hotRetentionSeg)
            {
                prefs.hot_doc_retention_mode = std::clamp(m_hotRetentionSeg->GetSelectedIndex(), 0, 2);
            }
            if (m_hotRetentionPctInput || m_hotRetentionPctSlider)
            {
                int finalPct = m_hotRetentionPctValue;
                if (m_hotRetentionPctInput)
                {
                    const std::string rawUtf8(m_hotRetentionPctInput->GetValue().ToUTF8());
                    int parsedClamped = finalPct;
                    if (lixteen::workbench::ParseHotDocFreeRamPercentText(rawUtf8, parsedClamped))
                    {
                        finalPct = parsedClamped;
                    }
                    else if (m_hotRetentionPctSlider)
                    {
                        finalPct = m_hotRetentionPctSlider->GetValue();
                    }
                }
                else if (m_hotRetentionPctSlider)
                {
                    finalPct = m_hotRetentionPctSlider->GetValue();
                }
                prefs.hot_doc_free_ram_percent =
                    lixteen::workbench::ClampHotDocFreeRamPercent(finalPct);
            }

            if (m_scopeBuilt[1] && m_swSchPageProtect)
            {
                prefs.sch_page_protect = m_swSchPageProtect->GetValue();
            }
            if (m_scopeBuilt[2] && m_pcbDynamicSeg)
            {
                prefs.pcb_copper_pad_conn       = m_pcbPadConn;
                prefs.pcb_copper_via_solid      = m_pcbViaSolid;
                prefs.pcb_copper_dynamic_live   = (m_pcbDynamicSeg->GetSelectedIndex() == 0);
                prefs.pcb_copper_spoke_width_mm = std::clamp(readDouble(m_pcbSpokeWInput, 0.25), 0.05, 5.0);
                prefs.pcb_copper_gap_mm         = std::clamp(readDouble(m_pcbThermalGapInput, 0.25), 0.05, 5.0);
                prefs.pcb_copper_min_width_mm   = std::clamp(readDouble(m_pcbMinWidthInput, 0.20), 0.05, 5.0);
                prefs.pcb_copper_clearance_mm   = std::clamp(readDouble(m_pcbClearanceInput, 0.25), 0.05, 10.0);
                prefs.pcb_copper_island_mode    = std::clamp(m_pcbIslandSeg->GetSelectedIndex(), 0, 2);
                prefs.pcb_copper_min_island_mm2 = std::clamp(readDouble(m_pcbIslandAreaInput, 10.0), 0.1, 1000.0);
                prefs.pcb_copper_corner_style   = std::clamp(m_pcbCornerStyleSeg->GetSelectedIndex(), 0, 2);
                prefs.pcb_copper_corner_rad_mm  = std::clamp(readDouble(m_pcbCornerRadInput, 0.50), 0.0, 20.0);
                prefs.pcb_pns_obstacle_mode     = m_pcbPnsMode;
                prefs.pcb_pns_corner_mode       = std::clamp(m_pcbPnsCornerSeg->GetSelectedIndex(), 0, 2);
                prefs.pcb_teardrops_default     = m_pcbTeardrops;
                prefs.pcb_pns_remove_loops      = m_swPcbRemoveLoops->GetValue();
                prefs.pcb_3d_suspend_on_2d      = m_swPcb3dSuspend->GetValue();
                prefs.pcb_3d_left_orbit         = m_swPcb3dOrbit->GetValue();
            }

            // Save AI Endpoint Config
            if (m_aiProviderSeg)
            {
                lixteen::ai::AiEndpointConfig aiCfg = m_host->LoadAiEndpointConfig();
                const int pi = m_aiProviderSeg->GetSelectedIndex();
                aiCfg.provider = (pi == 1) ? lixteen::ai::AiProviderKind::DeepSeek
                               : (pi == 2 ? lixteen::ai::AiProviderKind::OpenAiCompatible
                               : (pi == 3 ? lixteen::ai::AiProviderKind::AnthropicClaude
                                          : lixteen::ai::AiProviderKind::GoogleGemini));
                aiCfg.base_url                 = std::string(m_aiBaseUrlInput->GetValue().Trim(true).Trim(false).ToUTF8());
                aiCfg.model                    = std::string(m_aiModelInput->GetValue().Trim(true).Trim(false).ToUTF8());
                aiCfg.auto_route_by_complexity = m_swAiAutoRoute->GetValue();
                aiCfg.autonomous_mode          = m_swAiAutonomous->GetValue();
                aiCfg.enable_external_mcp      = m_swAiExtMcp->GetValue();
                m_host->SaveAiEndpointConfig(aiCfg);
            }

            m_host->ApplyUiPreferences(true);
            m_host->ConfigureAutoSaveTimer();

            if (m_scopeBuilt[0] && m_pcbSilkFontSeg &&
                m_host->ManagerFrame() && m_host->ManagerFrame()->Kiway().Player(FRAME_PCB_EDITOR, false))
            {
                std::string syncMail = "LIXTEEN_SYNC_PREFS";
                m_host->ManagerFrame()->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, syncMail,
                                                            m_host->ManagerFrame());
            }

            // 3. Push live Schematic preferences via ExpressMail if open AND Schematic scope was visited
            if (m_scopeBuilt[1] && m_schColorSeg &&
                m_host->ManagerFrame() && m_host->ManagerFrame()->Kiway().Player(FRAME_SCH, false))
            {
                const int scColIdx = std::clamp(m_schColorSeg->GetSelectedIndex(), 0, 2);
                const char* schThemeId = (scColIdx == 1) ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_DARK
                                       : (scColIdx == 2 ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_EYECARE
                                                        : COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT);
                nlohmann::json schReq = {
                    {"default_font", prefs.canvas_font},
                    {"line_mode", m_schLineMode},
                    {"drag_is_move", m_schDragIsMove},
                    {"auto_start_wires", m_swSchAutoWire->GetValue()},
                    {"autoplace_enable", m_swSchAutoPlace->GetValue()},
                    {"esc_clears_net_highlight", m_swSchEscClear->GetValue()},
                    {"allow_unconstrained_pin_swaps", m_swSchPinSwap->GetValue()},
                    {"repeat_offset_x_mil", readDouble(m_schRepXInput, 0.0)},
                    {"repeat_offset_y_mil", readDouble(m_schRepYInput, 100.0)},
                    {"repeat_label_inc", readInt(m_schRepIncInput, 1)},
                    {"hop_over_size_choice", m_schHopChoice},
                    {"junction_size_choice", m_schJunctionChoice},
                    {"default_junction_size_mil", m_schJunctionMil},
                    {"show_hidden_pins", m_swSchHiddenPins->GetValue()},
                    {"footprint_preview", m_swSchFpPreview->GetValue()},
                    {"show_erc_errors", m_swSchErcErr->GetValue()},
                    {"show_erc_warnings", m_swSchErcWarn->GetValue()},
                    {"grid_show", m_swSchGridShow->GetValue()},
                    {"grid_style", std::clamp(m_schGridStyleSeg->GetSelectedIndex(), 0, 2)},
                    {"color_theme", schThemeId},
                    {"field_names", std::string(m_schFieldNamesInput->GetValue().ToUTF8())},
                    {"new_power_symbols", m_schPowerScopeSeg->GetSelectedIndex() == 1 ? 2 : 1},
                    {"default_text_size_mil", readDouble(m_schDefTextMil, 50.0)},
                    {"default_wire_thickness_mil", readDouble(m_schDefWireMil, 6.0)},
                    {"default_bus_thickness_mil", readDouble(m_schDefBusMil, 12.0)},
                };
                std::string mail = "LIXTEEN_APPLY_SCH_PREFS:" + schReq.dump();
                m_host->ManagerFrame()->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, mail,
                                                            m_host->ManagerFrame());
            }

            // 4. Push live PCB preferences (only if PCB scope was visited!)
            if (m_scopeBuilt[2] && m_pcbColorSeg &&
                m_host->ManagerFrame() && m_host->ManagerFrame()->Kiway().Player(FRAME_PCB_EDITOR, false))
            {
                const int pcColIdx = std::clamp(m_pcbColorSeg->GetSelectedIndex(), 0, 2);
                const char* pcbThemeId = (pcColIdx == 1) ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_DARK
                                       : (pcColIdx == 2 ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_EYECARE
                                                        : COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT);
                auto packMeander = [](const MeanderProfileUi& m) -> nlohmann::json {
                    return {
                        {"min_a_mm", m.minA},
                        {"max_a_mm", m.maxA},
                        {"spacing_mm", m.spacing},
                        {"step_mm", m.step},
                        {"radius_pct", m.radiusPct},
                        {"rounded", m.rounded},
                        {"single_sided", m.singleSided},
                    };
                };
                const int clrIdx = m_pcbClrModeSeg->GetSelectedIndex();
                nlohmann::json pcbReq = {
                    {"pad_connection", m_pcbPadConn},
                    {"spoke_width_mm", prefs.pcb_copper_spoke_width_mm},
                    {"thermal_gap_mm", prefs.pcb_copper_gap_mm},
                    {"min_width_mm", prefs.pcb_copper_min_width_mm},
                    {"clearance_mm", prefs.pcb_copper_clearance_mm},
                    {"island_mode", prefs.pcb_copper_island_mode},
                    {"min_island_mm2", prefs.pcb_copper_min_island_mm2},
                    {"corner_style", prefs.pcb_copper_corner_style},
                    {"corner_radius_mm", prefs.pcb_copper_corner_rad_mm},
                    {"pns_obstacle_mode", prefs.pcb_pns_obstacle_mode},
                    {"pns_corner_mode", prefs.pcb_pns_corner_mode},
                    {"pns_remove_loops", prefs.pcb_pns_remove_loops},
                    {"magnetic_pads", std::clamp(m_pcbMagPadsSeg->GetSelectedIndex(), 0, 2)},
                    {"magnetic_tracks", std::clamp(m_pcbMagPadsSeg->GetSelectedIndex(), 0, 2)},
                    {"track_drag_action", std::clamp(m_pcbTrackDragSeg->GetSelectedIndex(), 0, 2)},
                    {"ctrl_click_highlight", m_swPcbCtrlHi->GetValue()},
                    {"esc_clears_highlight", m_swPcbEscHi->GetValue()},
                    {"op_track_pct", m_pcbOpSliders[0]->GetValue()},
                    {"op_via_pct", m_pcbOpSliders[1]->GetValue()},
                    {"op_pad_pct", m_pcbOpSliders[2]->GetValue()},
                    {"op_zone_pct", m_pcbOpSliders[3]->GetValue()},
                    {"op_shape_pct", m_pcbOpSliders[4]->GetValue()},
                    {"op_image_pct", m_pcbOpSliders[5]->GetValue()},
                    {"override_all_opacity", m_swPcbOverrideOp->GetValue()},
                    {"net_names", std::clamp(m_pcbNetNamesSeg->GetSelectedIndex(), 0, 3)},
                    {"track_clearance_mode", clrIdx == 0 ? 0 : (clrIdx == 2 ? 4 : 3)},
                    {"curved_ratsnest", m_swPcbCurvedRats->GetValue()},
                    {"pad_numbers", m_swPcbPadNums->GetValue()},
                    {"live_3d_refresh", m_swPcbLive3d->GetValue()},
                    {"grid_show", m_swPcbGridShow->GetValue()},
                    {"grid_style", std::clamp(m_pcbGridStyleSeg->GetSelectedIndex(), 0, 2)},
                    {"display_origin", std::clamp(m_pcbOriginSeg->GetSelectedIndex(), 0, 2)},
                    {"invert_y_axis", m_swPcbInvertY->GetValue()},
                    {"polar_coords", m_swPcbPolar->GetValue()},
                    {"color_theme", pcbThemeId},
                    {"meander_single", packMeander(m_meander[0])},
                    {"meander_diff", packMeander(m_meander[1])},
                    {"meander_skew", packMeander(m_meander[2])},
                };
                // Grid and 3D preferences must not round-trip unrelated board
                // defaults through display precision or a clamped input field.
                for (auto [key, input] : std::initializer_list<std::pair<const char*, wxTextCtrl*>>{
                         {"spoke_width_mm", m_pcbSpokeWInput}, {"thermal_gap_mm", m_pcbThermalGapInput},
                         {"min_width_mm", m_pcbMinWidthInput}, {"clearance_mm", m_pcbClearanceInput},
                         {"min_island_mm2", m_pcbIslandAreaInput}, {"corner_radius_mm", m_pcbCornerRadInput}})
                {
                    if (input && !input->IsModified())
                        pcbReq.erase(key);
                }
                for (const char* key : {"pad_connection", "island_mode", "corner_style",
                                        "meander_single", "meander_diff", "meander_skew"})
                {
                    if (m_pcbSnap.contains(key) && m_pcbSnap.at(key) == pcbReq.at(key))
                        pcbReq.erase(key);
                }
                std::string mail = "LIXTEEN_APPLY_PCB_PREFS:" + pcbReq.dump();
                m_host->ManagerFrame()->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, mail,
                                                            m_host->ManagerFrame());
            }

            if (m_host->ManagerFrame())
            {
                m_host->ManagerFrame()->Kiway().CommonSettingsChanged(0);
            }
            m_host->RefreshEditorBottomStrips(true);
            // Local "保存并应用" applies strictly to this machine's settings and NEVER triggers
            // cloud account sync. Periodic local->cloud backup & manual sync live exclusively in Account.
        }
    }

    LIXTEEN_WORKBENCH_HOST* m_host  = nullptr;
    SettingsCenterScope     m_scope = SettingsCenterScope::Common;

    wxStaticText*        m_headerTitle = nullptr;
    MacSegmentedControl* m_scopeSeg    = nullptr;
    MacStatusBadge*      m_statusToast = nullptr;
    wxSimplebook*        m_sidebarBook = nullptr;
    wxSimplebook*        m_pageBook    = nullptr;

    std::array<wxPanel*, 3>                               m_sidebarPanels{};
    std::array<wxBoxSizer*, 3>                            m_sidebarSizers{};
    std::array<bool, 3>                                   m_scopeBuilt{false, false, false};
    std::array<std::vector<std::function<void(bool)>>, 3> m_scopeNavSetters;
    std::array<std::vector<int>, 3>                       m_scopePageIds;
    std::array<std::vector<std::function<wxWindow*()>>, 3> m_scopePageFactories;
    std::array<int, 3>                                    m_activeLocalTab{0, 0, 0};
    std::shared_ptr<std::atomic<bool>>                    m_alive;
    int                                                   m_initCanvasType = 1;
    int                                                   m_initAaMode     = 2;

    nlohmann::json m_schSnap = nlohmann::json::object();
    nlohmann::json m_pcbSnap = nlohmann::json::object();

    // Common controls
    AppleAccountSidebarCard*  m_appleAccountCard    = nullptr;
    LixteenCloudAccountPanel* m_cloudAccountPanel   = nullptr;
    bool                      m_cloudPulledInDialog = false;
    MacStatusBadge*           m_autoSaveBadge      = nullptr;
    SequoiaToggleSwitch* m_swAutoSave          = nullptr;
    MacSegmentedControl* m_autoSaveIntervalSeg = nullptr;
    SequoiaToggleSwitch* m_swAutoSaveDeact     = nullptr;
    MacSegmentedControl* m_autoSaveLocSeg      = nullptr;
    wxPanel*             m_customDirPanel      = nullptr;
    wxTextCtrl*          m_autoSaveDirInput    = nullptr;
    wxTextCtrl*          m_autoSaveKeepInput   = nullptr;
    SequoiaToggleSwitch* m_swBackupEnable      = nullptr;
    MacSegmentedControl* m_backupFmtSeg        = nullptr;
    MacSegmentedControl* m_backupLocSeg        = nullptr;
    wxTextCtrl*          m_backupMaxMbInput    = nullptr;

    MacSegmentedControl* m_langSeg       = nullptr;
    MacSegmentedControl* m_uiFontSeg     = nullptr;
    MacSegmentedControl* m_uiScaleSeg    = nullptr;
    MacSegmentedControl* m_canvasFontSeg  = nullptr;
    MacSegmentedControl* m_pcbSilkFontSeg = nullptr;
    MacSegmentedControl* m_cjkFallbackSeg = nullptr;
    MacSegmentedControl* m_themeSeg      = nullptr;
    MacSegmentedControl* m_iconSizeSeg   = nullptr;
    wxTextCtrl*          m_ppiInput      = nullptr;
    MacSegmentedControl* m_rendererSeg   = nullptr;
    MacSegmentedControl* m_aaSeg         = nullptr;
    wxTextCtrl*          m_dimInput      = nullptr;
    SequoiaToggleSwitch* m_swMenuIcons   = nullptr;
    SequoiaToggleSwitch* m_swScrollbars  = nullptr;
    SequoiaToggleSwitch* m_swGridStripe  = nullptr;
    SequoiaToggleSwitch* m_swSysCursor   = nullptr;

    MacSegmentedControl* m_aiProviderSeg  = nullptr;
    wxTextCtrl*          m_aiBaseUrlInput = nullptr;
    wxTextCtrl*          m_aiModelInput   = nullptr;
    SequoiaToggleSwitch* m_swAiAutoRoute  = nullptr;
    SequoiaToggleSwitch* m_swAiAutonomous = nullptr;
    SequoiaToggleSwitch* m_swAiExtMcp     = nullptr;

    MacSegmentedControl* m_wheelModeSeg  = nullptr;
    MacSegmentedControl* m_leftDragSeg   = nullptr;
    MacSegmentedControl* m_rightDragSeg  = nullptr;
    SequoiaToggleSwitch* m_swZoomCenter  = nullptr;
    SequoiaToggleSwitch* m_swAutoPan     = nullptr;
    SequoiaToggleSwitch* m_swZoomAccel   = nullptr;
    SequoiaToggleSwitch* m_swHorizPan    = nullptr;
    SequoiaToggleSwitch* m_swWarpMouse       = nullptr;
    SequoiaToggleSwitch* m_swFullTextBoxPick = nullptr;
    SequoiaToggleSwitch* m_swSelectFirst = nullptr;
    SequoiaToggleSwitch* m_swHotkeyToast = nullptr;
    SequoiaToggleSwitch* m_swFocusFollow = nullptr;

    SequoiaToggleSwitch* m_swRememberFiles  = nullptr;
    wxTextCtrl*          m_historySizeInput = nullptr;
    MacSegmentedControl* m_pdfModeSeg       = nullptr;
    wxTextCtrl*          m_pdfPathInput     = nullptr;
    wxTextCtrl*          m_textEditorInput  = nullptr;

    SequoiaToggleSwitch* m_swGitEnable        = nullptr;
    wxTextCtrl*          m_gitIntervalInput   = nullptr;
    SequoiaToggleSwitch* m_swGitDefaultAuthor = nullptr;
    wxTextCtrl*          m_gitAuthorInput     = nullptr;
    wxTextCtrl*          m_gitEmailInput      = nullptr;
    SequoiaToggleSwitch* m_swApiEnable        = nullptr;
    wxTextCtrl*          m_pythonPathInput    = nullptr;
    wxTextCtrl*          m_clear3dDaysInput   = nullptr;
    int                  m_hotRetentionPctValue  = lixteen::workbench::kDefaultHotDocFreeRamPercent;
    MacStatusBadge*      m_hotRetentionBadge     = nullptr;
    MacSegmentedControl* m_hotRetentionSeg       = nullptr;
    wxSlider*            m_hotRetentionPctSlider = nullptr;
    wxTextCtrl*          m_hotRetentionPctInput  = nullptr;
    MacToolbarButton*    m_hotRetentionResetBtn  = nullptr;

    // Schematic controls
    int                                              m_schLineMode = 1;
    std::vector<std::pair<int, SequoiaVisualChoiceCard*>> m_schWireCards;
    bool                                             m_schDragIsMove = false;
    std::vector<std::pair<bool, SequoiaVisualChoiceCard*>> m_schDragCards;
    SequoiaToggleSwitch*                             m_swSchAutoWire    = nullptr;
    SequoiaToggleSwitch*                             m_swSchAutoPlace   = nullptr;
    SequoiaToggleSwitch*                             m_swSchEscClear    = nullptr;
    SequoiaToggleSwitch*                             m_swSchPinSwap     = nullptr;
    wxTextCtrl*                                      m_schRepXInput     = nullptr;
    wxTextCtrl*                                      m_schRepYInput     = nullptr;
    wxTextCtrl*                                      m_schRepIncInput   = nullptr;
    int                                              m_schHopChoice     = 0;
    std::vector<std::pair<int, SequoiaVisualChoiceCard*>> m_schHopCards;
    int                                              m_schJunctionChoice = 3;
    double                                           m_schJunctionMil    = 36.0;
    MacStatusBadge*                                  m_junctionBadge     = nullptr;
    SequoiaLiveDiagramBox*                           m_junctionPreviewBox = nullptr;
    MacSegmentedControl*                             m_junctionSeg       = nullptr;
    wxTextCtrl*                                      m_junctionMilInput  = nullptr;
    SequoiaToggleSwitch*                             m_swSchPageProtect  = nullptr;
    SequoiaToggleSwitch*                             m_swSchHiddenPins   = nullptr;
    SequoiaToggleSwitch*                             m_swSchFpPreview    = nullptr;
    SequoiaToggleSwitch*                             m_swSchErcErr       = nullptr;
    SequoiaToggleSwitch*                             m_swSchErcWarn      = nullptr;
    SequoiaToggleSwitch*                             m_swSchGridShow     = nullptr;
    MacSegmentedControl*                             m_schGridStyleSeg   = nullptr;
    MacSegmentedControl*                             m_schColorSeg       = nullptr;
    wxTextCtrl*                                      m_schFieldNamesInput = nullptr;
    MacSegmentedControl*                             m_schPowerScopeSeg  = nullptr;
    wxTextCtrl*                                      m_schDefTextMil     = nullptr;
    wxTextCtrl*                                      m_schDefWireMil     = nullptr;
    wxTextCtrl*                                      m_schDefBusMil      = nullptr;

    // PCB controls
    int                                              m_pcbPadConn = 1;
    std::vector<std::pair<int, SequoiaVisualChoiceCard*>> m_pcbPadConnCards;
    wxTextCtrl*                                      m_pcbSpokeWInput     = nullptr;
    wxTextCtrl*                                      m_pcbThermalGapInput = nullptr;
    bool                                             m_pcbViaSolid        = true;
    std::vector<std::pair<bool, SequoiaVisualChoiceCard*>> m_pcbViaCards;
    MacSegmentedControl*                             m_pcbDynamicSeg      = nullptr;
    wxTextCtrl*                                      m_pcbMinWidthInput   = nullptr;
    wxTextCtrl*                                      m_pcbClearanceInput  = nullptr;
    MacSegmentedControl*                             m_pcbIslandSeg       = nullptr;
    wxTextCtrl*                                      m_pcbIslandAreaInput = nullptr;
    wxStaticText*                                    m_islandEquivLbl     = nullptr;
    MacSegmentedControl*                             m_pcbCornerStyleSeg  = nullptr;
    wxTextCtrl*                                      m_pcbCornerRadInput  = nullptr;

    int                                              m_pcbPnsMode = 2;
    std::vector<std::pair<int, SequoiaVisualChoiceCard*>> m_pcbPnsCards;
    bool                                             m_pcbTeardrops = true;
    std::vector<std::pair<bool, SequoiaVisualChoiceCard*>> m_pcbTdCards;
    MacSegmentedControl*                             m_pcbPnsCornerSeg  = nullptr;
    SequoiaToggleSwitch*                             m_swPcbRemoveLoops = nullptr;
    MacSegmentedControl*                             m_pcbMagPadsSeg    = nullptr;
    MacSegmentedControl*                             m_pcbTrackDragSeg  = nullptr;
    SequoiaToggleSwitch*                             m_swPcbCtrlHi      = nullptr;
    SequoiaToggleSwitch*                             m_swPcbEscHi       = nullptr;

    std::array<MeanderProfileUi, 3>                  m_meander{};
    int                                              m_activeMeanderIdx = 0;
    MacSegmentedControl*                             m_meanderProfSeg   = nullptr;
    SequoiaLiveDiagramBox*                           m_meanderDiagram   = nullptr;
    std::vector<std::pair<bool, SequoiaVisualChoiceCard*>> m_meanderCornerCards;
    wxTextCtrl*                                      m_mMinAInput       = nullptr;
    wxTextCtrl*                                      m_mMaxAInput       = nullptr;
    wxTextCtrl*                                      m_mSpacingInput    = nullptr;
    wxTextCtrl*                                      m_mRadiusPctInput  = nullptr;
    MacSegmentedControl*                             m_mSideSeg         = nullptr;
    wxTextCtrl*                                      m_mStepInput       = nullptr;

    SequoiaToggleSwitch*                             m_swPcbOverrideOp = nullptr;
    std::array<wxSlider*, 6>                         m_pcbOpSliders{};
    MacSegmentedControl*                             m_pcbNetNamesSeg  = nullptr;
    MacSegmentedControl*                             m_pcbClrModeSeg   = nullptr;
    SequoiaToggleSwitch*                             m_swPcbCurvedRats = nullptr;
    SequoiaToggleSwitch*                             m_swPcbPadNums    = nullptr;
    SequoiaToggleSwitch*                             m_swPcbLive3d     = nullptr;
    SequoiaToggleSwitch*                             m_swPcbGridShow   = nullptr;
    MacSegmentedControl*                             m_pcbGridStyleSeg = nullptr;
    MacSegmentedControl*                             m_pcbOriginSeg    = nullptr;
    SequoiaToggleSwitch*                             m_swPcbInvertY    = nullptr;
    SequoiaToggleSwitch*                             m_swPcbPolar      = nullptr;
    MacSegmentedControl*                             m_pcbColorSeg     = nullptr;
    SequoiaToggleSwitch*                             m_swPcb3dSuspend  = nullptr;
    SequoiaToggleSwitch*                             m_swPcb3dOrbit    = nullptr;
};

}  // namespace

bool ShowLixteenSettingsCenterDialog(wxWindow* aParent,
                                     LIXTEEN_WORKBENCH_HOST* aHost,
                                     SettingsCenterScope aInitialScope,
                                     const std::string& aInitialPage)
{
    wxWeakRef<wxWindow> previous(wxWindow::FindFocus());
    bool accepted = false;
    {
        LixteenSettingsCenterDialog dlg(aParent, aHost, aInitialScope, aInitialPage);
        accepted = dlg.ShowModal() == wxID_OK;
    }
    // A modal invoked by a shortcut may have no button to restore focus to.
    // Never retain a pointer to a control rebuilt by a settings change.
    if (!accepted && previous && !previous->IsBeingDeleted() && previous->IsEnabled()
        && previous->IsShownOnScreen() && previous->CanAcceptFocus())
        previous->SetFocus();
    return accepted;
}

}  // namespace lixteen::wb
