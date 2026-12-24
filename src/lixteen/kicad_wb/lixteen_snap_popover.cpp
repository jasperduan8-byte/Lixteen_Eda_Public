#include "kicad_wb/lixteen_snap_popover.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_settings_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/contracts/snap_config_contract.h"

#include <lixteen_snap_runtime.h>
#include <lixteen_theme_bridge.h>
#include <lixteen_ui_fonts.h>

#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/display.h>
#include <wx/eventfilter.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/stattext.h>
#include <wx/weakref.h>
#include <wx/wupdlock.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace lixteen::wb
{

namespace
{

using lixteen::contracts::ApplySnapPreset;
using lixteen::contracts::CountEnabledObjectSnaps;
using lixteen::contracts::DetectSnapPreset;
using lixteen::contracts::SnapConfigState;
using lixteen::contracts::SnapEditorProfile;
using lixteen::contracts::SnapPreset;
using lixteen::contracts::SyncSnapProfileCommonFields;
using lixteen::contracts::TotalObjectSnapCount;

enum class SnapGlyphKind
{
    Hole = 0,
    Pad,
    Comp,
    Text,
    SegEnd,
    SegMid,
    ArcCenter,
    Intersect,
};

void DrawSnapGlyph(wxGraphicsContext& aGc,
                   SnapGlyphKind      aKind,
                   double             aX,
                   double             aY,
                   double             aSize,
                   const wxColour&    aColor)
{
    const double cx = aX + aSize * 0.5;
    const double cy = aY + aSize * 0.5;
    const double r  = aSize * 0.34;
    aGc.SetPen(aGc.CreatePen(wxGraphicsPenInfo(aColor, 1.35).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
    aGc.SetBrush(*wxTRANSPARENT_BRUSH);

    switch (aKind)
    {
        case SnapGlyphKind::Hole:
            aGc.DrawEllipse(cx - r, cy - r, r * 2.0, r * 2.0);
            aGc.StrokeLine(cx - aSize * 0.46, cy, cx - r * 0.45, cy);
            aGc.StrokeLine(cx + r * 0.45, cy, cx + aSize * 0.46, cy);
            aGc.StrokeLine(cx, cy - aSize * 0.46, cx, cy - r * 0.45);
            aGc.StrokeLine(cx, cy + r * 0.45, cx, cy + aSize * 0.46);
            break;

        case SnapGlyphKind::Pad:
            aGc.DrawRoundedRectangle(aX + aSize * 0.14, aY + aSize * 0.14,
                                     aSize * 0.72, aSize * 0.72, aSize * 0.18);
            aGc.SetPen(*wxTRANSPARENT_PEN);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(aColor)));
            aGc.DrawEllipse(cx - aSize * 0.12, cy - aSize * 0.12, aSize * 0.24, aSize * 0.24);
            break;

        case SnapGlyphKind::Comp:
            aGc.DrawRoundedRectangle(aX + aSize * 0.14, aY + aSize * 0.14,
                                     aSize * 0.72, aSize * 0.72, aSize * 0.14);
            aGc.StrokeLine(cx - aSize * 0.18, cy, cx + aSize * 0.18, cy);
            aGc.StrokeLine(cx, cy - aSize * 0.18, cx, cy + aSize * 0.18);
            break;

        case SnapGlyphKind::Text:
            aGc.StrokeLine(aX + aSize * 0.20, aY + aSize * 0.22, aX + aSize * 0.80, aY + aSize * 0.22);
            aGc.StrokeLine(cx, aY + aSize * 0.22, cx, aY + aSize * 0.80);
            aGc.StrokeLine(cx - aSize * 0.14, aY + aSize * 0.80, cx + aSize * 0.14, aY + aSize * 0.80);
            break;

        case SnapGlyphKind::SegEnd:
            aGc.StrokeLine(aX + aSize * 0.20, aY + aSize * 0.80, aX + aSize * 0.80, aY + aSize * 0.20);
            aGc.SetPen(*wxTRANSPARENT_PEN);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(aColor)));
            aGc.DrawRoundedRectangle(aX + aSize * 0.10, aY + aSize * 0.68, aSize * 0.22, aSize * 0.22, 1.0);
            aGc.DrawRoundedRectangle(aX + aSize * 0.68, aY + aSize * 0.10, aSize * 0.22, aSize * 0.22, 1.0);
            break;

        case SnapGlyphKind::SegMid:
        {
            aGc.StrokeLine(aX + aSize * 0.16, aY + aSize * 0.82, aX + aSize * 0.84, aY + aSize * 0.18);
            wxPoint2DDouble tri[4] = {
                {cx, cy - aSize * 0.19},
                {cx + aSize * 0.18, cy + aSize * 0.14},
                {cx - aSize * 0.18, cy + aSize * 0.14},
                {cx, cy - aSize * 0.19},
            };
            aGc.StrokeLines(4, tri);
            break;
        }

        case SnapGlyphKind::ArcCenter:
        {
            constexpr double kPi = 3.14159265358979323846;
            wxGraphicsPath path = aGc.CreatePath();
            path.AddArc(aX + aSize * 0.76, aY + aSize * 0.76, aSize * 0.56,
                        kPi, kPi * 1.5, true);
            aGc.StrokePath(path);
            aGc.SetPen(*wxTRANSPARENT_PEN);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(aColor)));
            aGc.DrawEllipse(aX + aSize * 0.58, aY + aSize * 0.58, aSize * 0.22, aSize * 0.22);
            break;
        }

        case SnapGlyphKind::Intersect:
            aGc.StrokeLine(aX + aSize * 0.22, aY + aSize * 0.22, aX + aSize * 0.78, aY + aSize * 0.78);
            aGc.StrokeLine(aX + aSize * 0.78, aY + aSize * 0.22, aX + aSize * 0.22, aY + aSize * 0.78);
            break;
    }
}

/// Restrained single-accent Sequoia object-snap toggle chip (34 DIP tall, 8 DIP radius).
class SnapOptionTile final : public wxControl
{
public:
    SnapOptionTile(wxWindow*                 aParent,
                   const wxString&           aLabel,
                   const wxString&           aTooltip,
                   SnapGlyphKind             aGlyph,
                   bool                      aChecked,
                   std::function<void(bool)> aOnToggle)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_label(aLabel)
        , m_glyph(aGlyph)
        , m_checked(aChecked)
        , m_onToggle(std::move(aOnToggle))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        SetToolTip(aTooltip);
        const int h = FromDIP(LixteenScaleUiDip(34));
        SetMinSize(wxSize(FromDIP(LixteenScaleUiDip(122)), h));

        Bind(wxEVT_PAINT, &SnapOptionTile::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&)
        {
            if (!m_masterEnabled) return;
            m_checked = !m_checked;
            Refresh(false);
            if (m_onToggle) m_onToggle(m_checked);
        });
    }

    void SetChecked(bool aChecked, bool aMasterEnabled)
    {
        if (m_checked == aChecked && m_masterEnabled == aMasterEnabled) return;
        m_checked       = aChecked;
        m_masterEnabled = aMasterEnabled;
        Refresh(false);
    }

protected:
    wxSize DoGetBestSize() const override
    {
        return wxSize(FromDIP(LixteenScaleUiDip(132)), FromDIP(LixteenScaleUiDip(34)));
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        const wxColour        pbg = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
        dc.SetBackground(wxBrush(pbg));
        dc.Clear();

        const bool     active = m_checked && m_masterEnabled;
        const double   rad    = FromDIP(8);
        const wxColour fillCol = active
            ? pal.accentBlueSoftBg
            : (m_hovered && m_masterEnabled ? pal.btnHoverBg : pal.pillSlotBg);
        const wxColour rimCol  = active
            ? pal.accentBlue
            : (m_hovered && m_masterEnabled ? pal.btnCapsuleBorder : pal.hairline);
        const wxColour iconCol = active
            ? pal.accentBlue
            : (m_masterEnabled ? pal.textSecondary : pal.hairline);
        const wxColour textCol = !m_masterEnabled
            ? pal.textSecondary
            : (active ? pal.textPrimary : pal.textToolbarIdle);

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rimCol, active ? 1.15 : 0.9)));
                gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, rad);

                // Left crisp monochrome/accent vector glyph
                const double gSz = FromDIP(14);
                DrawSnapGlyph(*gc, m_glyph, FromDIP(9), (sz.y - gSz) * 0.5, gSz, iconCol);

                // Right subtle rounded checkbox
                const double cbSz = FromDIP(14);
                const double cbX  = sz.x - cbSz - FromDIP(9);
                const double cbY  = (sz.y - cbSz) * 0.5;
                if (active)
                {
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentBlue)));
                    gc->DrawRoundedRectangle(cbX, cbY, cbSz, cbSz, FromDIP(4));

                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(wxColour(255, 255, 255), 1.6)
                                                 .Cap(wxCAP_ROUND)
                                                 .Join(wxJOIN_ROUND)));
                    wxPoint2DDouble ck[3] = {
                        {cbX + cbSz * 0.25, cbY + cbSz * 0.52},
                        {cbX + cbSz * 0.44, cbY + cbSz * 0.72},
                        {cbX + cbSz * 0.76, cbY + cbSz * 0.32},
                    };
                    gc->StrokeLines(3, ck);
                }
                else
                {
                    gc->SetBrush(*wxTRANSPARENT_BRUSH);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.1)));
                    gc->DrawRoundedRectangle(cbX + 0.5, cbY + 0.5, cbSz - 1.0, cbSz - 1.0, FromDIP(4));
                }
            }
        }

        // Crisp GDI text after wxGraphicsContext scope ends (per docs/UI_DESIGN_SPEC.md)
        const wxFont f = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL,
                                             active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
        dc.SetFont(f);
        dc.SetTextForeground(textCol);
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        const int textLeft = FromDIP(28);
        const int maxW     = std::max(10, sz.x - textLeft - FromDIP(28));
        const wxString fit = wxControl::Ellipsize(m_label, dc, wxELLIPSIZE_END, maxW);
        int tw = 0, th = 0;
        dc.GetTextExtent(fit, &tw, &th);
        dc.DrawText(fit, textLeft, (sz.y - th) / 2);
    }

    wxString                  m_label;
    SnapGlyphKind             m_glyph         = SnapGlyphKind::Hole;
    bool                      m_checked       = false;
    bool                      m_masterEnabled = true;
    bool                      m_hovered       = false;
    std::function<void(bool)> m_onToggle;
};

/// 4-preset Sequoia segmented strip supporting an unselected Custom state (-1).
class SnapPresetStrip final : public wxControl
{
public:
    SnapPresetStrip(wxWindow* aParent, std::function<void(SnapPreset)> aOnSelect)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_onSelect(std::move(aOnSelect))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        m_labels = {
            wxString::FromUTF8("常用"),
            wxString::FromUTF8("中心"),
            wxString::FromUTF8("端点"),
            wxString::FromUTF8("仅栅格"),
        };
        const int h = FromDIP(LixteenScaleUiDip(28));
        SetMinSize(wxSize(FromDIP(240), h));

        Bind(wxEVT_PAINT, &SnapPresetStrip::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_MOTION, [this](wxMouseEvent& aEvt)
        {
            const int idx = hitIndex(aEvt.GetPosition().x);
            if (idx != m_hoverIdx)
            {
                m_hoverIdx = idx;
                Refresh(false);
            }
        });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&)
        {
            if (m_hoverIdx != -1)
            {
                m_hoverIdx = -1;
                Refresh(false);
            }
        });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt)
        {
            const int idx = hitIndex(aEvt.GetPosition().x);
            if (idx < 0 || idx >= 4) return;
            const SnapPreset p = static_cast<SnapPreset>(idx + 1);
            if (m_onSelect) m_onSelect(p);
        });
    }

    void SetActivePreset(SnapPreset aPreset, bool aMasterEnabled)
    {
        const int nextIdx = aMasterEnabled ? (static_cast<int>(aPreset) - 1) : -1;
        if (m_activeIdx != nextIdx)
        {
            m_activeIdx = nextIdx;
            Refresh(false);
        }
    }

protected:
    wxSize DoGetBestSize() const override
    {
        return wxSize(FromDIP(264), FromDIP(LixteenScaleUiDip(28)));
    }

private:
    int hitIndex(int aX) const
    {
        const int w = GetClientSize().x;
        if (w <= 0) return -1;
        return std::clamp(aX * 4 / w, 0, 3);
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        const wxColour        pbg = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
        dc.SetBackground(wxBrush(pbg));
        dc.Clear();

        const double pad  = FromDIP(2);
        const double segW = (sz.x - pad * 2.0) / 4.0;
        const double segH = sz.y - pad * 2.0;

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.pillSlotBg)));
                gc->DrawRoundedRectangle(0, 0, sz.x, sz.y, FromDIP(8));

                for (int i = 0; i < 4; ++i)
                {
                    const double sx = pad + i * segW;
                    if (i == m_activeIdx)
                    {
                        gc->SetBrush(gc->CreateBrush(wxBrush(pal.pillActiveBg)));
                        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 0.9)));
                        gc->DrawRoundedRectangle(sx + 0.5, pad + 0.5, segW - 1.0, segH - 1.0, FromDIP(6));
                    }
                    else if (i == m_hoverIdx)
                    {
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->SetBrush(gc->CreateBrush(wxBrush(pal.btnHoverBg)));
                        gc->DrawRoundedRectangle(sx, pad, segW, segH, FromDIP(6));
                    }
                }
            }
        }

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        for (int i = 0; i < 4; ++i)
        {
            const bool active = (i == m_activeIdx);
            const wxFont f = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL,
                                                 active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
            dc.SetFont(f);
            dc.SetTextForeground(active ? pal.textPrimary : pal.textSecondary);
            int tw = 0, th = 0;
            dc.GetTextExtent(m_labels[static_cast<size_t>(i)], &tw, &th);
            const int cx = static_cast<int>(std::lround(pad + (i + 0.5) * segW));
            dc.DrawText(m_labels[static_cast<size_t>(i)], cx - tw / 2, (sz.y - th) / 2);
        }
    }

    std::vector<wxString>           m_labels;
    int                             m_activeIdx = 0;
    int                             m_hoverIdx  = -1;
    std::function<void(SnapPreset)> m_onSelect;
};

class LixteenSnapPopoverWindow final : public wxDialog, public wxEventFilter
{
public:
    LixteenSnapPopoverWindow(wxWindow*               aParent,
                             FRAME_T                 aFrameType,
                             wxWindow*               aAnchor,
                             const wxPoint&          aAnchorClientPos,
                             LIXTEEN_WORKBENCH_HOST* aHost)
        : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("抓取点设置"),
                   wxDefaultPosition, wxDefaultSize,
                   wxBORDER_NONE | wxFRAME_FLOAT_ON_PARENT | wxFRAME_NO_TASKBAR)
        , m_isPcb(aFrameType == FRAME_PCB_EDITOR || aFrameType == FRAME_FOOTPRINT_EDITOR)
        , m_anchor(aAnchor)
        , m_host(aHost)
    {
        SetName(wxS("LixteenCustomStyledDialog"));
        wxWindowUpdateLocker freezeGuard(this);

        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        SetBackgroundColour(pal.cardBg);
        SetForegroundColour(pal.textPrimary);
        ApplyMacWindowTitlebarTheme(this, pal.dark);

        auto* outerSz = new wxBoxSizer(wxVERTICAL);
        m_card        = new MacCardPanel(this, 12);
        m_card->SetCardColours(pal.cardBg, pal.hairline);

        auto* root = new wxBoxSizer(wxVERTICAL);

        // --- 1. Header Row: Title + Count + Independent/Sync + Master Toggle ---
        auto* hdrRow   = new wxBoxSizer(wxHORIZONTAL);
        auto* titleLbl = new wxStaticText(
            m_card, wxID_ANY,
            wxString::FromUTF8(m_isPcb ? "PCB 抓取点" : "原理图抓取点"));
        LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
        titleLbl->SetForegroundColour(pal.textPrimary);

        m_countLbl = new wxStaticText(m_card, wxID_ANY, wxS("6/8"));
        LixteenSetWindowFontRole(m_countLbl, LIXTEEN_FONT_ROLE::MONO_CODE);
        m_countLbl->SetForegroundColour(pal.textSecondary);

        m_syncBtn = new MacToolbarButton(m_card, wxID_ANY, wxString::FromUTF8("独立配置"),
                                         MacIconId::None, MacButtonVariant::Capsule);
        m_syncBtn->SetMinHeightDip(24);
        m_syncBtn->SetToolTip(wxString::FromUTF8("切换原理图与 PCB 是否独立保存抓取点开关"));

        m_masterSw = new SequoiaToggleSwitch(m_card, true);
        m_masterSw->SetToolTip(wxString::FromUTF8("对象抓取总开关"));

        hdrRow->Add(titleLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        hdrRow->Add(m_countLbl, 0, wxALIGN_CENTER_VERTICAL);
        hdrRow->AddStretchSpacer(1);
        hdrRow->Add(m_syncBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        hdrRow->Add(m_masterSw, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        auto* sep1 = new wxPanel(m_card, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        sep1->SetBackgroundColour(pal.hairline);
        root->Add(sep1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(10));

        // --- 2. Segmented Presets Row ---
        m_presetStrip = new SnapPresetStrip(m_card, [this](SnapPreset aPreset)
        {
            commitMutation([this, aPreset](SnapConfigState& aCfg)
            {
                aCfg.master_enabled = true;
                ApplySnapPreset(m_isPcb ? aCfg.pcb : aCfg.sch, aPreset, m_isPcb);
            });
        });
        root->Add(m_presetStrip, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        // --- 3. Symmetric 2-Column Object Snap Grid ---
        auto* gridSz = new wxGridSizer(0, 2, FromDIP(6), FromDIP(6));
        auto  addTile = [&](const char* aLabel, const char* aTip, SnapGlyphKind aGlyph,
                           bool SnapEditorProfile::* aMember)
        {
            auto* tile = new SnapOptionTile(
                m_card, wxString::FromUTF8(aLabel), wxString::FromUTF8(aTip), aGlyph, true,
                [this, aMember](bool aNewVal)
                {
                    commitMutation([this, aMember, aNewVal](SnapConfigState& aCfg)
                    {
                        auto& prof = m_isPcb ? aCfg.pcb : aCfg.sch;
                        prof.*aMember = aNewVal;
                    });
                });
            gridSz->Add(tile, 1, wxEXPAND);
            m_tiles.push_back({tile, aMember});
        };

        if (m_isPcb)
        {
            addTile("孔中心",     "抓取过孔、插件钻孔与安装孔中心",     SnapGlyphKind::Hole,      &SnapEditorProfile::hole_center);
            addTile("焊盘中心",   "抓取贴片与插件焊盘中心",             SnapGlyphKind::Pad,       &SnapEditorProfile::pad_center);
            addTile("器件中心",   "抓取封装原点与主体几何中心",         SnapGlyphKind::Comp,      &SnapEditorProfile::comp_center);
            addTile("字符 / 丝印", "抓取位号、丝印与文本中心锚点",       SnapGlyphKind::Text,      &SnapEditorProfile::text_char);
            addTile("线段起终点", "抓取走线与图形线段起终点、角点",     SnapGlyphKind::SegEnd,    &SnapEditorProfile::seg_end);
            addTile("线段中点",   "抓取走线与图形线段中点",             SnapGlyphKind::SegMid,    &SnapEditorProfile::seg_mid);
            addTile("圆弧 / 圆心", "抓取圆弧与整圆圆心、象限点",         SnapGlyphKind::ArcCenter, &SnapEditorProfile::arc_center);
            addTile("交点 / 节点", "抓取走线与图形交叉节点",             SnapGlyphKind::Intersect, &SnapEditorProfile::intersect);
        }
        else
        {
            addTile("引脚端点",   "抓取器件引脚电气连接端点",           SnapGlyphKind::Pad,       &SnapEditorProfile::pad_center);
            addTile("器件中心",   "抓取符号原点与主体中心",             SnapGlyphKind::Comp,      &SnapEditorProfile::comp_center);
            addTile("字符 / 标号", "抓取位号、数值与网络标号锚点",       SnapGlyphKind::Text,      &SnapEditorProfile::text_char);
            addTile("导线起终点", "抓取导线、总线与图形起终点",         SnapGlyphKind::SegEnd,    &SnapEditorProfile::seg_end);
            addTile("线段中点",   "抓取导线与图形线段中点",             SnapGlyphKind::SegMid,    &SnapEditorProfile::seg_mid);
            addTile("交点 / 节点", "抓取导线 T 接点与十字节点",          SnapGlyphKind::Intersect, &SnapEditorProfile::intersect);
        }
        root->Add(gridSz, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

        auto* sep2 = new wxPanel(m_card, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        sep2->SetBackgroundColour(pal.hairline);
        root->Add(sep2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(10));

        // --- 4. Footer Compact Switches & Radius Slider ---
        auto addSwitchRow = [&](const char* aTitle, const char* aTip, SequoiaToggleSwitch*& aOutSw)
        {
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            auto* lbl = new wxStaticText(m_card, wxID_ANY, wxString::FromUTF8(aTitle));
            LixteenSetWindowFontRole(lbl, LIXTEEN_FONT_ROLE::CONTROL);
            lbl->SetForegroundColour(pal.textPrimary);
            if (aTip && *aTip) lbl->SetToolTip(wxString::FromUTF8(aTip));
            aOutSw = new SequoiaToggleSwitch(m_card, true);
            if (aTip && *aTip) aOutSw->SetToolTip(wxString::FromUTF8(aTip));
            row->Add(lbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            row->Add(aOutSw, 0, wxALIGN_CENTER_VERTICAL);
            root->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(7));
        };

        addSwitchRow("背景栅格吸附",         "开启后在无对象抓点时自动步进对齐至背景栅格", m_gridSw);
        addSwitchRow("文字全框任意字母抓取", "点击字符串任意字母（含首尾与镂空区）均可命中，无需点中心", m_fullTextSw);
        addSwitchRow("左键按住直接抓起移动", "悬停文字或器件直接按住拖移，空白处拖移仍为框选", m_directDrgSw);

        auto* radRow = new wxBoxSizer(wxHORIZONTAL);
        auto* radLbl = new wxStaticText(m_card, wxID_ANY, wxString::FromUTF8("吸附半径"));
        LixteenSetWindowFontRole(radLbl, LIXTEEN_FONT_ROLE::CONTROL);
        radLbl->SetForegroundColour(pal.textSecondary);
        m_radSlider = new wxSlider(m_card, wxID_ANY, 18,
                                   SnapConfigState::kMinSnapRadiusPx,
                                   SnapConfigState::kMaxSnapRadiusPx,
                                   wxDefaultPosition, wxSize(FromDIP(128), -1));
        m_radVal = new wxStaticText(m_card, wxID_ANY, wxS("18px"));
        LixteenSetWindowFontRole(m_radVal, LIXTEEN_FONT_ROLE::MONO_CODE);
        m_radVal->SetForegroundColour(pal.textSecondary);
        m_radVal->SetMinSize(wxSize(FromDIP(38), -1));

        radRow->Add(radLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        radRow->Add(m_radSlider, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        radRow->Add(m_radVal, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(radRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

        auto* hintLbl = new wxStaticText(
            m_card, wxID_ANY,
            wxString::FromUTF8("按住 Alt 临时屏蔽吸附 · 右键底栏快速开关 · Esc 关闭"));
        LixteenSetWindowFontRole(hintLbl, LIXTEEN_FONT_ROLE::CAPTION);
        hintLbl->SetForegroundColour(pal.textSecondary);
        root->Add(hintLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(11));

        m_card->SetSizer(root);
        outerSz->Add(m_card, 1, wxEXPAND);

        m_masterSw->SetOnChanged([this](bool aVal)
        {
            commitMutation([aVal](SnapConfigState& aCfg) { aCfg.master_enabled = aVal; });
        });
        m_syncBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            commitMutation([](SnapConfigState& aCfg) { aCfg.sync_sch_pcb = !aCfg.sync_sch_pcb; });
        });
        m_gridSw->SetOnChanged([this](bool aVal)
        {
            commitMutation([this, aVal](SnapConfigState& aCfg)
            {
                (m_isPcb ? aCfg.pcb : aCfg.sch).grid_snap = aVal;
            });
        });
        m_fullTextSw->SetOnChanged([this](bool aVal)
        {
            commitMutation([aVal](SnapConfigState& aCfg) { aCfg.full_text_box_pick = aVal; });
        });
        m_directDrgSw->SetOnChanged([this](bool aVal)
        {
            if (m_host) m_host->ApplyLeftDragDirectMove(aVal);
        });
        m_radSlider->Bind(wxEVT_SLIDER, [this](wxCommandEvent&)
        {
            const int v = m_radSlider->GetValue();
            m_radVal->SetLabel(wxString::Format(wxS("%dpx"), v));
            commitMutation([v](SnapConfigState& aCfg) { aCfg.snap_radius_px = v; });
        });

        syncUiFromRuntime();

        const int minCardW = std::max(FromDIP(LixteenScaleUiDip(352)),
                                      hintLbl->GetBestSize().x + FromDIP(28));
        m_card->SetMinSize(wxSize(minCardW, -1));
        SetSizerAndFit(outerSz);
        SyncWindowSubtreeExplorerTheme(this, pal.dark);
        LixteenApplyUiFontToWindowTree(this);
        Fit();

        // Anchor cleanly right above the bottom-strip pill (clamped to current monitor)
        const wxPoint anchorScreen = aAnchor->ClientToScreen(aAnchorClientPos);
        const wxSize  dlgSz        = GetSize();
        int           x            = anchorScreen.x - dlgSz.x + FromDIP(96);
        int           y            = anchorScreen.y - dlgSz.y - FromDIP(6);

        const int    dispIdx = wxDisplay::GetFromWindow(aAnchor);
        const wxRect area    = (dispIdx != wxNOT_FOUND) ? wxDisplay(dispIdx).GetClientArea()
                                                        : wxDisplay(0u).GetClientArea();
        x = std::clamp(x, area.GetLeft() + FromDIP(8),
                       std::max(area.GetLeft() + FromDIP(8), area.GetRight() - dlgSz.x - FromDIP(8)));
        if (y < area.GetTop() + FromDIP(8))
        {
            y = std::min(area.GetBottom() - dlgSz.y - FromDIP(8),
                         anchorScreen.y + aAnchor->GetSize().y + FromDIP(6));
        }
        SetPosition(wxPoint(x, y));

        Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& aEvt)
        {
            if (aEvt.GetKeyCode() == WXK_ESCAPE)
            {
                Dismiss();
                return;
            }
            aEvt.Skip();
        });
        Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& aEvt)
        {
            if (!aEvt.GetActive() && !m_dismissed)
            {
                Dismiss();
            }
            aEvt.Skip();
        });
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&)
        {
            Dismiss();
        });

        wxEvtHandler::AddFilter(this);
        m_filterInstalled = true;
    }

    ~LixteenSnapPopoverWindow() override
    {
        uninstallFilter();
    }

    void Dismiss()
    {
        if (m_dismissed) return;
        m_dismissed = true;
        uninstallFilter();
        s_lastDismissAt     = std::chrono::steady_clock::now();
        s_lastDismissAnchor = m_anchor.get();
        if (s_activePopover.get() == this)
        {
            s_activePopover = nullptr;
        }
        if (IsShown())
        {
            Hide();
        }
        if (m_host)
        {
            m_host->RefreshEditorBottomStrips(false);
        }
        if (wxTheApp)
        {
            wxWeakRef<LixteenSnapPopoverWindow> weakSelf(this);
            wxTheApp->CallAfter([weakSelf]()
            {
                if (auto* self = weakSelf.get())
                {
                    if (!self->IsBeingDeleted())
                        self->Destroy();
                }
            });
        }
    }

    int FilterEvent(wxEvent& aEvent) override
    {
        if (m_dismissed || !IsShown())
        {
            return Event_Skip;
        }
        const wxEventType et = aEvent.GetEventType();
        if (et == wxEVT_LEFT_DOWN || et == wxEVT_RIGHT_DOWN || et == wxEVT_MIDDLE_DOWN ||
            et == wxEVT_MENU_OPEN)
        {
            if (wxWindow* target = wxDynamicCast(aEvent.GetEventObject(), wxWindow))
            {
                if (isDescendantOrSelf(target))
                {
                    return Event_Skip;
                }
            }
            // Immediately dismiss and pass the click STRAIGHT THROUGH to canvas / toolbar / dock!
            Dismiss();
            return Event_Skip;
        }
        return Event_Skip;
    }

    static wxWeakRef<LixteenSnapPopoverWindow>     s_activePopover;
    static std::chrono::steady_clock::time_point   s_lastDismissAt;
    static wxWindow*                               s_lastDismissAnchor;

private:
    struct TileBinding
    {
        SnapOptionTile* tile = nullptr;
        bool SnapEditorProfile::* member = nullptr;
    };

    bool isDescendantOrSelf(wxWindow* aWin) const
    {
        for (wxWindow* cur = aWin; cur != nullptr; cur = cur->GetParent())
        {
            if (cur == static_cast<const wxWindow*>(this))
                return true;
        }
        return false;
    }

    void uninstallFilter()
    {
        if (m_filterInstalled)
        {
            wxEvtHandler::RemoveFilter(this);
            m_filterInstalled = false;
        }
    }

    void commitMutation(std::function<void(SnapConfigState&)> aMutator)
    {
        SnapConfigState cfg = LixteenGetSnapConfig();
        aMutator(cfg);
        if (cfg.sync_sch_pcb)
        {
            if (m_isPcb) SyncSnapProfileCommonFields(cfg.pcb, cfg.sch);
            else SyncSnapProfileCommonFields(cfg.sch, cfg.pcb);
        }
        if (m_host)
        {
            m_host->ApplyAndPersistSnapConfig(cfg, true);
        }
        syncUiFromRuntime();
    }

    void syncUiFromRuntime()
    {
        const SnapConfigState    cfg  = LixteenGetSnapConfig();
        const SnapEditorProfile& prof = m_isPcb ? cfg.pcb : cfg.sch;
        const int                cnt  = CountEnabledObjectSnaps(prof, m_isPcb);
        const int                tot  = TotalObjectSnapCount(m_isPcb);

        m_countLbl->SetLabel(wxString::Format(wxS("%d/%d"), cnt, tot));
        m_syncBtn->SetLabel(wxString::FromUTF8(cfg.sync_sch_pcb ? "双端同步" : "独立配置"));
        m_masterSw->SetValue(cfg.master_enabled, false);
        m_presetStrip->SetActivePreset(DetectSnapPreset(prof, m_isPcb), cfg.master_enabled);

        for (const auto& tb : m_tiles)
        {
            if (tb.tile && tb.member)
                tb.tile->SetChecked(prof.*(tb.member), cfg.master_enabled);
        }

        m_gridSw->SetValue(prof.grid_snap, false);
        m_fullTextSw->SetValue(cfg.full_text_box_pick, false);
        if (m_host)
        {
            m_directDrgSw->SetValue(m_host->IsLeftDragDirectMove(), false);
        }
        m_radSlider->SetValue(cfg.snap_radius_px);
        m_radVal->SetLabel(wxString::Format(wxS("%dpx"), cfg.snap_radius_px));
        m_card->Layout();
    }

    bool                        m_isPcb           = false;
    bool                        m_dismissed       = false;
    bool                        m_filterInstalled = false;
    wxWeakRef<wxWindow>         m_anchor;
    LIXTEEN_WORKBENCH_HOST*     m_host            = nullptr;
    MacCardPanel*               m_card            = nullptr;
    wxStaticText*               m_countLbl        = nullptr;
    MacToolbarButton*           m_syncBtn         = nullptr;
    SequoiaToggleSwitch*        m_masterSw        = nullptr;
    SnapPresetStrip*            m_presetStrip     = nullptr;
    std::vector<TileBinding>    m_tiles;
    SequoiaToggleSwitch*        m_gridSw          = nullptr;
    SequoiaToggleSwitch*        m_fullTextSw      = nullptr;
    SequoiaToggleSwitch*        m_directDrgSw     = nullptr;
    wxSlider*                   m_radSlider       = nullptr;
    wxStaticText*               m_radVal          = nullptr;
};

wxWeakRef<LixteenSnapPopoverWindow>   LixteenSnapPopoverWindow::s_activePopover;
std::chrono::steady_clock::time_point LixteenSnapPopoverWindow::s_lastDismissAt{};
wxWindow*                             LixteenSnapPopoverWindow::s_lastDismissAnchor = nullptr;

}  // namespace

void ShowLixteenSnapPopover(FRAME_T                 aFrameType,
                            wxWindow*               aAnchor,
                            const wxPoint&          aAnchorClientPos,
                            LIXTEEN_WORKBENCH_HOST* aHost)
{
    if (!aAnchor || !aHost) return;

    if (auto* existing = LixteenSnapPopoverWindow::s_activePopover.get())
    {
        existing->Dismiss();
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (LixteenSnapPopoverWindow::s_lastDismissAnchor == aAnchor &&
        std::chrono::duration_cast<std::chrono::milliseconds>(
            now - LixteenSnapPopoverWindow::s_lastDismissAt).count() < 260)
    {
        return;
    }

    wxWindow* top = wxGetTopLevelParent(aAnchor);
    auto*     pop = new LixteenSnapPopoverWindow(
        top ? top : aAnchor, aFrameType, aAnchor, aAnchorClientPos, aHost);
    LixteenSnapPopoverWindow::s_activePopover = pop;
    pop->Show();
    pop->Raise();
}

}  // namespace lixteen::wb
