#include "kicad_wb/lixteen_modular_layout_dialog.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/str.h"

#include <lixteen_theme_bridge.h>

#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/listbox.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>

namespace lixteen::wb
{

using namespace lixteen::pcb;

class LixteenModularLayoutDialog::MiniPreviewCanvas : public wxPanel
{
public:
    MiniPreviewCanvas(wxWindow* aParent)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                  wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(260, 155)));
        Bind(wxEVT_PAINT, &MiniPreviewCanvas::onPaint, this);
    }

    void SetTemplate(const ModularTemplate* aTpl)
    {
        if (aTpl)
        {
            m_hasTpl = true;
            m_tpl    = *aTpl;
        }
        else
        {
            m_hasTpl = false;
            m_tpl    = ModularTemplate{};
        }
        Refresh(false);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz = GetClientSize();
        dc.SetBackground(wxBrush(wxColour(15, 20, 28)));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // Subtle border
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(wxColour(48, 60, 78), 1.0)));
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

        if (!m_hasTpl || m_tpl.footprints.empty())
        {
            dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            dc.SetTextForeground(wxColour(138, 154, 178));
            const wxString msg = wxString::FromUTF8("选择左侧模块查看 2D 布局与走线预览");
            int            tw = 0, th = 0;
            dc.GetTextExtent(msg, &tw, &th);
            dc.DrawText(msg, (sz.x - tw) / 2, (sz.y - th) / 2);
            return;
        }

        double minX = std::numeric_limits<double>::max();
        double minY = std::numeric_limits<double>::max();
        double maxX = std::numeric_limits<double>::lowest();
        double maxY = std::numeric_limits<double>::lowest();

        auto expand = [&](double x, double y) {
            minX = std::min(minX, x);
            minY = std::min(minY, y);
            maxX = std::max(maxX, x);
            maxY = std::max(maxY, y);
        };

        for (const auto& fp : m_tpl.footprints)
        {
            expand(fp.x_mm - fp.bbox_w_mm * 0.5, fp.y_mm - fp.bbox_h_mm * 0.5);
            expand(fp.x_mm + fp.bbox_w_mm * 0.5, fp.y_mm + fp.bbox_h_mm * 0.5);
        }
        for (const auto& t : m_tpl.tracks)
        {
            expand(t.x1_mm, t.y1_mm);
            expand(t.x2_mm, t.y2_mm);
        }
        for (const auto& v : m_tpl.vias)
            expand(v.x_mm, v.y_mm);
        for (const auto& z : m_tpl.zones)
            for (const auto& [px, py] : z.outline_mm)
                expand(px, py);

        const double spanW = std::max(4.0, maxX - minX);
        const double spanH = std::max(4.0, maxY - minY);
        const double pad   = FromDIP(16);
        const double scale = std::min((sz.x - 2.0 * pad) / spanW, (sz.y - 2.0 * pad) / spanH);
        const double cx    = (minX + maxX) * 0.5;
        const double cy    = (minY + maxY) * 0.5;
        auto toScreen = [&](double x, double y) -> wxPoint2DDouble {
            return wxPoint2DDouble(sz.x * 0.5 + (x - cx) * scale,
                                   sz.y * 0.5 + (y - cy) * scale);
        };

        // 1. Zones
        for (const auto& z : m_tpl.zones)
        {
            if (z.outline_mm.size() < 3) continue;
            const bool isBot = (z.layer_id != 0);
            gc->SetBrush(gc->CreateBrush(wxBrush(isBot ? wxColour(37, 99, 235, 58) : wxColour(220, 68, 68, 58))));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(isBot ? wxColour(59, 130, 246, 150) : wxColour(239, 68, 68, 150), 1.0)));
            wxGraphicsPath path = gc->CreatePath();
            const auto p0 = toScreen(z.outline_mm[0].first, z.outline_mm[0].second);
            path.MoveToPoint(p0.m_x, p0.m_y);
            for (size_t i = 1; i < z.outline_mm.size(); ++i)
            {
                const auto pi = toScreen(z.outline_mm[i].first, z.outline_mm[i].second);
                path.AddLineToPoint(pi.m_x, pi.m_y);
            }
            path.CloseSubpath();
            gc->DrawPath(path);
        }

        // 2. Tracks
        for (const auto& t : m_tpl.tracks)
        {
            const bool   isBot = (t.layer_id != 0);
            const double lw    = std::clamp(t.width_mm * scale, 1.3, 6.0);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                isBot ? wxColour(74, 158, 255) : wxColour(244, 92, 92), lw).Cap(wxCAP_ROUND)));
            const auto p1 = toScreen(t.x1_mm, t.y1_mm);
            const auto p2 = toScreen(t.x2_mm, t.y2_mm);
            gc->StrokeLine(p1.m_x, p1.m_y, p2.m_x, p2.m_y);
        }

        // 3. Footprints
        dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.0));
        for (size_t i = 0; i < m_tpl.footprints.size(); ++i)
        {
            const auto&  fp = m_tpl.footprints[i];
            const auto   c  = toScreen(fp.x_mm, fp.y_mm);
            const double rw = std::max(8.0, fp.bbox_w_mm * scale);
            const double rh = std::max(6.0, fp.bbox_h_mm * scale);
            const bool   isAnchor = (static_cast<int>(i) == m_tpl.anchor_slot_idx);

            gc->SetBrush(gc->CreateBrush(wxBrush(fp.bottom_layer ? wxColour(30, 58, 108, 180)
                                                                 : wxColour(42, 52, 68, 210))));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                isAnchor ? wxColour(250, 204, 21) : wxColour(180, 198, 220), isAnchor ? 1.8 : 1.0)));
            gc->DrawRoundedRectangle(c.m_x - rw * 0.5, c.m_y - rh * 0.5, rw, rh, 2.5);
        }

        // 4. Vias
        for (const auto& v : m_tpl.vias)
        {
            const auto   c = toScreen(v.x_mm, v.y_mm);
            const double r = std::clamp(v.dia_mm * 0.5 * scale, 2.2, 5.5);
            gc->SetBrush(gc->CreateBrush(wxBrush(wxColour(234, 179, 8))));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawEllipse(c.m_x - r, c.m_y - r, r * 2.0, r * 2.0);
            gc->SetBrush(gc->CreateBrush(wxBrush(wxColour(15, 20, 28))));
            gc->DrawEllipse(c.m_x - r * 0.45, c.m_y - r * 0.45, r * 0.9, r * 0.9);
        }

        // Draw crisp ref labels via GDI
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetTextForeground(wxColour(241, 245, 249));
        for (const auto& fp : m_tpl.footprints)
        {
            const auto c   = toScreen(fp.x_mm, fp.y_mm);
            wxString   lbl = wxString::FromUTF8(fp.ref);
            int        tw = 0, th = 0;
            dc.GetTextExtent(lbl, &tw, &th);
            dc.DrawText(lbl, static_cast<int>(c.m_x) - tw / 2, static_cast<int>(c.m_y) - th / 2);
        }
    }

    bool            m_hasTpl = false;
    ModularTemplate m_tpl;
};

LixteenModularLayoutDialog::LixteenModularLayoutDialog(
    wxWindow*                    aParent,
    const ModularDialogContext&  aCtx,
    const std::filesystem::path& aLibraryDir,
    int                          aInitialTab,
    ApplyCallback                aOnApply)
    : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("PCB 模块化布局与复用中心"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , m_ctx(aCtx)
    , m_libDir(aLibraryDir)
    , m_onApply(std::move(aOnApply))
    , m_dark(GetMacPalette(LixteenGetActiveThemeMode()).dark)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    SetBackgroundColour(pal.chromeBg);
    SetMinSize(FromDIP(wxSize(760, 520)));
    SetSize(FromDIP(wxSize(820, 565)));

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Top Header + 2-Tab Switcher
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* titleCol = new wxBoxSizer(wxVERTICAL);
    auto* titleLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("模块化布局与一键复用"));
    titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 2.0));
    titleLbl->SetForegroundColour(pal.textPrimary);
    auto* subLbl = new wxStaticText(
        this, wxID_ANY,
        wxString::FromUTF8("同板多通道自动匹配一键复用 · 跨工程 .lxmod.json 模块库 · 全程单步 Ctrl+Z 原子撤销"));
    subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
    subLbl->SetForegroundColour(pal.textSecondary);
    titleCol->Add(titleLbl, 0);
    titleCol->Add(subLbl, 0, wxTOP, FromDIP(2));
    hdrRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL);

    m_tabSeg = new MacSegmentedControl(this, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("复用布局到同类通道"), wxEmptyString},
        {MacIconId::None, wxString::FromUTF8("跨工程复用模块库"), wxEmptyString},
    });
    m_tabSeg->SetMinSize(FromDIP(wxSize(290, 30)));
    m_tabSeg->SetSelectedIndex(aInitialTab == 1 ? 1 : 0);
    m_tabSeg->SetOnChanged([this](int aIdx) {
        if (m_book) m_book->ChangeSelection(static_cast<size_t>(aIdx));
        if (aIdx == 1) reloadLibraryList();
    });
    hdrRow->Add(m_tabSeg, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(16));

    // Book with 2 pages
    m_book = new wxSimplebook(this, wxID_ANY);
    m_book->SetBackgroundColour(pal.chromeBg);

    auto* page0 = new wxPanel(m_book, wxID_ANY);
    page0->SetBackgroundColour(pal.chromeBg);
    buildSameBoardTab(page0);
    m_book->AddPage(page0, wxS("SameBoard"));

    auto* page1 = new wxPanel(m_book, wxID_ANY);
    page1->SetBackgroundColour(pal.chromeBg);
    buildLibraryTab(page1);
    m_book->AddPage(page1, wxS("Library"));

    m_book->ChangeSelection(aInitialTab == 1 ? 1 : 0);
    root->Add(m_book, 1, wxEXPAND | wxALL, FromDIP(14));

    SetSizer(root);
    refreshSameBoardMatches();
    reloadLibraryList();
    SyncWindowSubtreeExplorerTheme(this, m_dark);
    CentreOnParent();
}

void LixteenModularLayoutDialog::buildSameBoardTab(wxWindow* aParent)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    auto* sz = new wxBoxSizer(wxVERTICAL);

    // Source Summary Card
    auto* srcCard = new MacCardPanel(aParent, 10);
    srcCard->SetCardColours(pal.cardBg, pal.hairline);
    auto* srcRow = new wxBoxSizer(wxHORIZONTAL);

    std::string srcText;
    if (m_ctx.has_source_template)
    {
        char buf[256]{};
        std::snprintf(buf, sizeof(buf),
                      "源模块：%s（%d 个器件 · %d 段内部走线 · %d 个过孔 · %d 块覆铜 · 约 %.1f×%.1f mm）",
                      m_ctx.source_template.name.c_str(),
                      m_ctx.selection_fp_count,
                      m_ctx.selection_track_count,
                      m_ctx.selection_via_count,
                      m_ctx.selection_zone_count,
                      m_ctx.source_template.bbox_w_mm,
                      m_ctx.source_template.bbox_h_mm);
        srcText = buf;
    }
    else
    {
        srcText = "尚未在 PCB 画布中选中源模块：请先框选一组已布局布线的器件，或切换右侧「跨工程复用模块库」直接套用模板";
    }
    m_srcInfoLbl = new wxStaticText(srcCard, wxID_ANY, wxString::FromUTF8(srcText));
    m_srcInfoLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
    m_srcInfoLbl->SetForegroundColour(m_ctx.has_source_template ? pal.textPrimary : pal.textSecondary);
    srcRow->Add(m_srcInfoLbl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));

    auto* saveLibBtn = new MacToolbarButton(srcCard, wxID_ANY, wxString::FromUTF8("＋ 存入模块库"),
                                            MacIconId::None, MacButtonVariant::Capsule);
    saveLibBtn->SetMinHeightDip(26);
    saveLibBtn->Enable(m_ctx.has_source_template);
    saveLibBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptAndSaveSourceToLibrary(); });
    srcRow->Add(saveLibBtn, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(8));
    srcCard->SetSizer(srcRow);
    sz->Add(srcCard, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Middle Split: Left Matched Channels | Right Reuse Options
    auto* mid = new wxBoxSizer(wxHORIZONTAL);

    // Left Card: Matched Channels
    auto* leftCard = new MacCardPanel(aParent, 10);
    leftCard->SetCardColours(pal.cardBg, pal.hairline);
    auto* leftSz = new wxBoxSizer(wxVERTICAL);

    auto* lHdr = new wxBoxSizer(wxHORIZONTAL);
    auto* lTitle = new wxStaticText(leftCard, wxID_ANY, wxString::FromUTF8("自动识别到的同类目标通道"));
    lTitle->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
    lTitle->SetForegroundColour(pal.textPrimary);
    lHdr->Add(lTitle, 1, wxALIGN_CENTER_VERTICAL);

    auto* selAllBtn = new MacToolbarButton(leftCard, wxID_ANY, wxString::FromUTF8("全选"),
                                           MacIconId::None, MacButtonVariant::QuickChip);
    selAllBtn->SetMinHeightDip(22);
    selAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        for (unsigned i = 0; i < m_channelList->GetCount(); ++i) m_channelList->Check(i, true);
    });
    auto* selNoneBtn = new MacToolbarButton(leftCard, wxID_ANY, wxString::FromUTF8("清空"),
                                            MacIconId::None, MacButtonVariant::QuickChip);
    selNoneBtn->SetMinHeightDip(22);
    selNoneBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        for (unsigned i = 0; i < m_channelList->GetCount(); ++i) m_channelList->Check(i, false);
    });
    lHdr->Add(selAllBtn, 0, wxRIGHT, FromDIP(4));
    lHdr->Add(selNoneBtn, 0);
    leftSz->Add(lHdr, 0, wxEXPAND | wxALL, FromDIP(10));

    m_channelList = new wxCheckListBox(leftCard, wxID_ANY);
    m_channelList->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
    m_channelList->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { updateSameBoardPairingSummary(); });
    leftSz->Add(m_channelList, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));

    auto* mapLbl = new wxStaticText(leftCard, wxID_ANY, wxString::FromUTF8("位号自动配对明细（源 → 目标）："));
    mapLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
    mapLbl->SetForegroundColour(pal.textSecondary);
    leftSz->Add(mapLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    m_pairingDetail = new wxTextCtrl(leftCard, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                     FromDIP(wxSize(-1, 74)),
                                     wxTE_MULTILINE | wxTE_RICH2 | wxTE_READONLY | wxBORDER_NONE);
    LixteenSetWindowFontRole(m_pairingDetail, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    leftSz->Add(m_pairingDetail, 0, wxEXPAND | wxALL, FromDIP(10));

    leftCard->SetSizer(leftSz);
    mid->Add(leftCard, 5, wxEXPAND | wxRIGHT, FromDIP(10));

    // Right Card: Arrangement & Copy Options
    auto* rightCard = new MacCardPanel(aParent, 10);
    rightCard->SetCardColours(pal.cardBg, pal.hairline);
    auto* rSz = new wxBoxSizer(wxVERTICAL);

    auto* rTitle = new wxStaticText(rightCard, wxID_ANY, wxString::FromUTF8("排列方式与复制选项"));
    rTitle->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
    rTitle->SetForegroundColour(pal.textPrimary);
    rSz->Add(rTitle, 0, wxALL, FromDIP(10));

    auto addLabel = [&](const char* txt) {
        auto* l = new wxStaticText(rightCard, wxID_ANY, wxString::FromUTF8(txt));
        l->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
        l->SetForegroundColour(pal.textSecondary);
        rSz->Add(l, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(4));
    };

    addLabel("目标通道摆放方式");
    m_arrangeSeg = new MacSegmentedControl(rightCard, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("横向阵列"), wxEmptyString},
        {MacIconId::None, wxString::FromUTF8("2×2 矩阵"), wxEmptyString},
        {MacIconId::None, wxString::FromUTF8("原地贴合主IC"), wxEmptyString},
    });
    m_arrangeSeg->SetSelectedIndex(0);
    rSz->Add(m_arrangeSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    auto* gapRow = new wxBoxSizer(wxHORIZONTAL);
    auto* gapLbl = new wxStaticText(rightCard, wxID_ANY, wxString::FromUTF8("通道外框间距 (mm)"));
    gapLbl->SetForegroundColour(pal.textSecondary);
    m_gapCtrl = new wxTextCtrl(rightCard, wxID_ANY, wxS("4.0"), wxDefaultPosition, FromDIP(wxSize(76, 24)));
    gapRow->Add(gapLbl, 1, wxALIGN_CENTER_VERTICAL);
    gapRow->Add(m_gapCtrl, 0, wxALIGN_CENTER_VERTICAL);
    rSz->Add(gapRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    addLabel("整体旋转角度");
    m_rotSeg = new MacSegmentedControl(rightCard, wxID_ANY, {
        {MacIconId::None, wxS("0°"), wxEmptyString},
        {MacIconId::None, wxS("90°"), wxEmptyString},
        {MacIconId::None, wxS("180°"), wxEmptyString},
        {MacIconId::None, wxS("270°"), wxEmptyString},
    });
    m_rotSeg->SetSelectedIndex(0);
    rSz->Add(m_rotSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    auto addChk = [&](wxCheckBox*& aOut, const char* aLbl, bool aDef) {
        aOut = new wxCheckBox(rightCard, wxID_ANY, wxString::FromUTF8(aLbl));
        aOut->SetValue(aDef);
        aOut->SetForegroundColour(pal.textPrimary);
        rSz->Add(aOut, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
    };
    addChk(m_mirrorChk, "镜像翻转到底层 (Top ↔ Bot)", false);
    addChk(m_copyTrkChk, "复制模块内部走线与圆弧（安全重映射网络）", true);
    addChk(m_copyViaChk, "复制模块内部过孔", true);
    addChk(m_copyZoneChk, "复制局部覆铜区并自动填充", true);
    addChk(m_syncSilkChk, "同步位号 / 数值丝印偏移与角度", true);
    addChk(m_groupChk, "自动编为模块组（支持整体拖动 / 旋转 / 锁定）", true);

    rightCard->SetSizer(rSz);
    mid->Add(rightCard, 4, wxEXPAND);
    sz->Add(mid, 1, wxEXPAND);

    // Bottom CTA Row
    auto* foot = new wxBoxSizer(wxHORIZONTAL);
    m_sameStatusLbl = new wxStaticText(aParent, wxID_ANY, wxString::FromUTF8("就绪"));
    m_sameStatusLbl->SetForegroundColour(pal.textSecondary);
    foot->Add(m_sameStatusLbl, 1, wxALIGN_CENTER_VERTICAL);

    auto* closeBtn = new MacToolbarButton(aParent, wxID_CANCEL, wxString::FromUTF8("关闭"),
                                          MacIconId::None, MacButtonVariant::Capsule);
    closeBtn->SetMinHeightDip(30);
    closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });

    auto* applyBtn = new MacToolbarButton(aParent, wxID_ANY, wxString::FromUTF8("一键复用布局"),
                                          MacIconId::None, MacButtonVariant::PrimaryAccent);
    applyBtn->SetMinHeightDip(30);
    applyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onApplySameBoard(); });

    foot->Add(closeBtn, 0, wxRIGHT, FromDIP(8));
    foot->Add(applyBtn, 0);
    sz->Add(foot, 0, wxEXPAND | wxTOP, FromDIP(12));

    aParent->SetSizer(sz);
}

void LixteenModularLayoutDialog::buildLibraryTab(wxWindow* aParent)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    auto* sz = new wxBoxSizer(wxVERTICAL);

    // Top Action Bar
    auto* bar = new wxBoxSizer(wxHORIZONTAL);
    m_libSearchCtrl = new wxTextCtrl(aParent, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(220, 26)));
    m_libSearchCtrl->SetHint(wxString::FromUTF8("搜索已保存模块（如 Buck / Type-C / CAN）..."));
    m_libSearchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { reloadLibraryList(); });
    bar->Add(m_libSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    auto* saveBtn = new MacToolbarButton(aParent, wxID_ANY, wxString::FromUTF8("＋ 存当前选中"),
                                         MacIconId::None, MacButtonVariant::PrimaryAccent);
    saveBtn->SetMinHeightDip(26);
    saveBtn->Enable(m_ctx.has_source_template);
    saveBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptAndSaveSourceToLibrary(); });

    auto* importBtn = new MacToolbarButton(aParent, wxID_ANY, wxString::FromUTF8("导入"),
                                           MacIconId::None, MacButtonVariant::Capsule);
    importBtn->SetMinHeightDip(26);
    importBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        wxFileDialog dlg(this, wxString::FromUTF8("导入 Lixteen 复用模块 (.lxmod.json)"),
                         wxEmptyString, wxEmptyString,
                         wxString::FromUTF8("Lixteen 模块文件 (*.lxmod.json;*.json)|*.lxmod.json;*.json"),
                         wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dlg.ShowModal() != wxID_OK) return;
        std::ifstream ifs(std::filesystem::path(dlg.GetPath().ToStdWstring()));
        if (!ifs.is_open()) return;
        std::ostringstream ss;
        ss << ifs.rdbuf();
        ModularTemplate tpl;
        if (!DeserializeModularTemplateJson(ss.str(), tpl) || tpl.footprints.empty())
        {
            ShowSequoiaNotice(this, "导入失败", "模块文件格式无效或不包含器件数据。", SequoiaDialogIcon::Warning);
            return;
        }
        SaveModularTemplateToDir(m_libDir, tpl);
        reloadLibraryList();
    });

    auto* exportBtn = new MacToolbarButton(aParent, wxID_ANY, wxString::FromUTF8("导出"),
                                           MacIconId::None, MacButtonVariant::Capsule);
    exportBtn->SetMinHeightDip(26);
    exportBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_selectedLibIdx < 0 || m_selectedLibIdx >= static_cast<int>(m_filteredLibTemplates.size()))
            return;
        const auto& tpl = m_filteredLibTemplates[m_selectedLibIdx];
        wxFileDialog dlg(this, wxString::FromUTF8("导出复用模块供团队分享"),
                         wxEmptyString, wxString::FromUTF8(tpl.id + ".lxmod.json"),
                         wxString::FromUTF8("Lixteen 模块文件 (*.lxmod.json)|*.lxmod.json"),
                         wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dlg.ShowModal() != wxID_OK) return;
        std::ofstream ofs(std::filesystem::path(dlg.GetPath().ToStdWstring()), std::ios::binary);
        if (ofs.is_open())
        {
            ofs << SerializeModularTemplateJson(tpl);
            if (m_libStatusLbl)
                m_libStatusLbl->SetLabel(wxString::FromUTF8("已导出模块：" + tpl.name));
        }
    });

    auto* delBtn = new MacToolbarButton(aParent, wxID_ANY, wxString::FromUTF8("删除"),
                                        MacIconId::None, MacButtonVariant::Capsule);
    delBtn->SetMinHeightDip(26);
    delBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_selectedLibIdx < 0 || m_selectedLibIdx >= static_cast<int>(m_filteredLibTemplates.size()))
            return;
        const auto& tpl = m_filteredLibTemplates[m_selectedLibIdx];
        SequoiaActionDialogSpec delSpec;
        delSpec.title           = "删除模块";
        delSpec.message         = "确定从本地模块库删除「" + tpl.name + "」？";
        delSpec.icon            = SequoiaDialogIcon::Warning;
        delSpec.primary_label   = "删除";
        delSpec.primary_variant = MacButtonVariant::DangerSoft;
        if (ShowSequoiaActionDialog(this, delSpec).action != SequoiaDialogAction::Primary)
            return;
        DeleteModularTemplateFromDir(m_libDir, tpl.id);
        reloadLibraryList();
    });

    bar->Add(saveBtn, 0, wxRIGHT, FromDIP(4));
    bar->Add(importBtn, 0, wxRIGHT, FromDIP(4));
    bar->Add(exportBtn, 0, wxRIGHT, FromDIP(4));
    bar->Add(delBtn, 0);
    sz->Add(bar, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Middle Split: Left Saved Module List | Right Preview + Live Board Match
    auto* mid = new wxBoxSizer(wxHORIZONTAL);

    auto* leftCard = new MacCardPanel(aParent, 10);
    leftCard->SetCardColours(pal.cardBg, pal.hairline);
    auto* lSz = new wxBoxSizer(wxVERTICAL);
    auto* lHd = new wxStaticText(leftCard, wxID_ANY, wxString::FromUTF8("本地已收藏复用模块"));
    lHd->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
    lHd->SetForegroundColour(pal.textPrimary);
    lSz->Add(lHd, 0, wxALL, FromDIP(10));

    m_libList = new wxListBox(leftCard, wxID_ANY);
    m_libList->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
    m_libList->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
        selectLibraryIndex(m_libList->GetSelection());
    });
    lSz->Add(m_libList, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    leftCard->SetSizer(lSz);
    mid->Add(leftCard, 4, wxEXPAND | wxRIGHT, FromDIP(10));

    auto* rightCard = new MacCardPanel(aParent, 10);
    rightCard->SetCardColours(pal.cardBg, pal.hairline);
    auto* rSz = new wxBoxSizer(wxVERTICAL);

    m_previewCanvas = new MiniPreviewCanvas(rightCard);
    rSz->Add(m_previewCanvas, 0, wxEXPAND | wxALL, FromDIP(10));

    m_libMetaLbl = new wxStaticText(rightCard, wxID_ANY, wxString::FromUTF8("尚未选择模块"));
    m_libMetaLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
    m_libMetaLbl->SetForegroundColour(pal.textPrimary);
    rSz->Add(m_libMetaLbl, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    auto* mLbl = new wxStaticText(rightCard, wxID_ANY, wxString::FromUTF8("在当前 PCB 自动匹配到的目标电路实例："));
    mLbl->SetForegroundColour(pal.textSecondary);
    rSz->Add(mLbl, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(4));

    m_libMatchList = new wxCheckListBox(rightCard, wxID_ANY);
    m_libMatchList->SetMinSize(FromDIP(wxSize(-1, 88)));
    rSz->Add(m_libMatchList, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

    m_libArrangeSeg = new MacSegmentedControl(rightCard, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("原地贴合主IC"), wxEmptyString},
        {MacIconId::None, wxString::FromUTF8("横向阵列"), wxEmptyString},
        {MacIconId::None, wxString::FromUTF8("2×2 矩阵"), wxEmptyString},
    });
    m_libArrangeSeg->SetSelectedIndex(0);
    rSz->Add(m_libArrangeSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    rightCard->SetSizer(rSz);
    mid->Add(rightCard, 6, wxEXPAND);
    sz->Add(mid, 1, wxEXPAND);

    // Bottom CTA Row
    auto* foot = new wxBoxSizer(wxHORIZONTAL);
    m_libStatusLbl = new wxStaticText(aParent, wxID_ANY,
                                      wxString::FromUTF8("模块库目录：") + wxString(m_libDir.wstring()));
    m_libStatusLbl->SetForegroundColour(pal.textSecondary);
    foot->Add(m_libStatusLbl, 1, wxALIGN_CENTER_VERTICAL);

    auto* closeBtn = new MacToolbarButton(aParent, wxID_CANCEL, wxString::FromUTF8("关闭"),
                                          MacIconId::None, MacButtonVariant::Capsule);
    closeBtn->SetMinHeightDip(30);
    closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });

    auto* applyLibBtn = new MacToolbarButton(aParent, wxID_ANY, wxString::FromUTF8("套用该模块到当前板"),
                                             MacIconId::None, MacButtonVariant::PrimaryAccent);
    applyLibBtn->SetMinHeightDip(30);
    applyLibBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onApplyLibraryTemplate(); });

    foot->Add(closeBtn, 0, wxRIGHT, FromDIP(8));
    foot->Add(applyLibBtn, 0);
    sz->Add(foot, 0, wxEXPAND | wxTOP, FromDIP(12));

    aParent->SetSizer(sz);
}

void LixteenModularLayoutDialog::refreshSameBoardMatches()
{
    m_channelList->Clear();
    m_sameMatches.clear();

    if (!m_ctx.has_source_template)
    {
        m_sameStatusLbl->SetLabel(wxString::FromUTF8("请先在 PCB 画布框选源模块，或切换至「跨工程复用模块库」"));
        updateSameBoardPairingSummary();
        return;
    }

    std::vector<std::string> excludeRefs;
    for (const auto& fp : m_ctx.source_template.footprints)
        excludeRefs.push_back(fp.ref);

    m_sameMatches = MatchTemplateAgainstBoard(m_ctx.source_template, m_ctx.board_footprints, excludeRefs);

    for (size_t i = 0; i < m_sameMatches.size(); ++i)
    {
        const auto& m = m_sameMatches[i];
        const std::string methodLbl = (m.match_method == "hierarchical_sheet") ? "层级子图" : "拓扑自动匹配";
        char buf[256]{};
        std::snprintf(buf, sizeof(buf), "%s  [%s · %d/%d 匹配]",
                      m.label.c_str(), methodLbl.c_str(), m.matched_count, m.total_slots);
        m_channelList->Append(wxString::FromUTF8(buf));
        m_channelList->Check(static_cast<unsigned>(i), true);
    }

    if (m_sameMatches.empty())
    {
        m_sameStatusLbl->SetLabel(wxString::FromUTF8("当前板未检测到其他结构相同的未复用通道（仍可点击「存入模块库」供新工程复用）"));
    }
    else
    {
        m_channelList->SetSelection(0);
        char buf[128]{};
        std::snprintf(buf, sizeof(buf), "已自动匹配到 %zu 个同类通道，点击右侧「一键复用布局」即可完成", m_sameMatches.size());
        m_sameStatusLbl->SetLabel(wxString::FromUTF8(buf));
    }
    updateSameBoardPairingSummary();
}

void LixteenModularLayoutDialog::updateSameBoardPairingSummary()
{
    if (!m_pairingDetail) return;
    const int sel = m_channelList ? m_channelList->GetSelection() : wxNOT_FOUND;
    if (sel < 0 || sel >= static_cast<int>(m_sameMatches.size()))
    {
        m_pairingDetail->SetValue(wxString::FromUTF8("选中上方任意通道查看源器件到目标器件的自动配对关系。"));
        return;
    }
    const auto& m = m_sameMatches[sel];
    std::string lines;
    for (const auto& [slotIdx, dstRef] : m.slot_to_ref)
    {
        if (slotIdx < 0 || slotIdx >= static_cast<int>(m_ctx.source_template.footprints.size()))
            continue;
        if (!lines.empty()) lines += "   |   ";
        lines += m_ctx.source_template.footprints[slotIdx].ref + " → " + dstRef;
    }
    m_pairingDetail->SetValue(wxString::FromUTF8(lines));
}

void LixteenModularLayoutDialog::reloadLibraryList()
{
    m_allLibTemplates = LoadModularTemplatesFromDir(m_libDir);
    const std::string q = m_libSearchCtrl ? lixteen::util::ToLowerAscii(SafeUtf8(m_libSearchCtrl->GetValue())) : std::string();

    m_filteredLibTemplates.clear();
    m_libList->Clear();

    for (const auto& tpl : m_allLibTemplates)
    {
        if (!q.empty())
        {
            const std::string hay = lixteen::util::ToLowerAscii(tpl.name + " " + tpl.category + " " + tpl.description);
            if (hay.find(q) == std::string::npos)
                continue;
        }
        char buf[256]{};
        std::snprintf(buf, sizeof(buf), "%s  (%zu 器件 · %zu 走线)",
                      tpl.name.c_str(), tpl.footprints.size(), tpl.tracks.size());
        m_libList->Append(wxString::FromUTF8(buf));
        m_filteredLibTemplates.push_back(tpl);
    }

    if (!m_filteredLibTemplates.empty())
    {
        m_libList->SetSelection(0);
        selectLibraryIndex(0);
    }
    else
    {
        selectLibraryIndex(-1);
    }
}

void LixteenModularLayoutDialog::selectLibraryIndex(int aIdx)
{
    m_selectedLibIdx = aIdx;
    m_libMatchList->Clear();
    m_libMatches.clear();

    if (aIdx < 0 || aIdx >= static_cast<int>(m_filteredLibTemplates.size()))
    {
        m_previewCanvas->SetTemplate(nullptr);
        m_libMetaLbl->SetLabel(wxString::FromUTF8("本地模块库暂无匹配条目：先在 PCB 选中一组布好线的电路点击「存当前选中」"));
        return;
    }

    const auto& tpl = m_filteredLibTemplates[aIdx];
    m_previewCanvas->SetTemplate(&tpl);

    char meta[256]{};
    std::snprintf(meta, sizeof(meta), "%s  ·  %zu 器件 · %zu 走线 · %zu 过孔 · %zu 覆铜 · %.1f×%.1f mm",
                  tpl.name.c_str(), tpl.footprints.size(), tpl.tracks.size(),
                  tpl.vias.size(), tpl.zones.size(), tpl.bbox_w_mm, tpl.bbox_h_mm);
    m_libMetaLbl->SetLabel(wxString::FromUTF8(meta));

    m_libMatches = MatchTemplateAgainstBoard(tpl, m_ctx.board_footprints, {});
    for (size_t i = 0; i < m_libMatches.size(); ++i)
    {
        const auto& m = m_libMatches[i];
        char buf[256]{};
        std::snprintf(buf, sizeof(buf), "%s  [%d/%d 器件匹配]",
                      m.label.c_str(), m.matched_count, m.total_slots);
        m_libMatchList->Append(wxString::FromUTF8(buf));
        m_libMatchList->Check(static_cast<unsigned>(i), true);
    }
}

void LixteenModularLayoutDialog::promptAndSaveSourceToLibrary()
{
    if (!m_ctx.has_source_template)
        return;

    std::string rawName;
    if (!ShowSequoiaTextPrompt(this, "保存为跨工程复用模块",
                               "请输入模块名称（如：MP2359_5V_Buck / TypeC_ESD_保护）：",
                               m_ctx.source_template.name, rawName, "保存"))
        return;

    const std::string name = lixteen::util::TrimAscii(rawName);
    if (name.empty())
        return;

    ModularTemplate tpl = m_ctx.source_template;
    tpl.name            = name;
    // Generate filesystem-safe unique id from name + timestamp
    std::string slug;
    for (char ch : name)
    {
        if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-')
            slug.push_back(ch);
        else if (ch == ' ')
            slug.push_back('_');
    }
    if (slug.empty()) slug = "module";
    tpl.id = slug + "_" + std::to_string(static_cast<long long>(std::time(nullptr)));

    std::filesystem::path savedPath;
    if (SaveModularTemplateToDir(m_libDir, tpl, &savedPath))
    {
        if (m_sameStatusLbl)
            m_sameStatusLbl->SetLabel(wxString::FromUTF8("已存入跨工程模块库：" + tpl.name));
        reloadLibraryList();
        if (m_tabSeg && m_book)
        {
            m_tabSeg->SetSelectedIndex(1);
            m_book->ChangeSelection(1);
        }
    }
    else
    {
        ShowSequoiaNotice(this, "保存失败", "无法写入本地模块库目录，请检查磁盘权限。", SequoiaDialogIcon::Warning);
    }
}

void LixteenModularLayoutDialog::onApplySameBoard()
{
    if (!m_ctx.has_source_template || !m_onApply)
        return;

    ModularApplyRequest req;
    req.tpl = m_ctx.source_template;
    for (size_t i = 0; i < m_sameMatches.size(); ++i)
    {
        if (m_channelList->IsChecked(static_cast<unsigned>(i)))
            req.matches.push_back(m_sameMatches[i]);
    }
    if (req.matches.empty())
    {
        ShowSequoiaNotice(this, "提示", "请至少勾选一个目标通道。", SequoiaDialogIcon::Info);
        return;
    }

    const int arrIdx = m_arrangeSeg ? m_arrangeSeg->GetSelectedIndex() : 0;
    req.options.arrange_mode = (arrIdx == 1) ? ModularArrangeMode::Grid2D
                             : (arrIdx == 2) ? ModularArrangeMode::InPlaceOnAnchor
                                             : ModularArrangeMode::RowArray;
    req.options.origin_x_mm  = m_ctx.anchor_x_mm;
    req.options.origin_y_mm  = m_ctx.anchor_y_mm;
    double gap = 4.0;
    if (m_gapCtrl && m_gapCtrl->GetValue().ToDouble(&gap))
        req.options.gap_mm = std::clamp(gap, 0.5, 100.0);
    const int rotIdx         = m_rotSeg ? m_rotSeg->GetSelectedIndex() : 0;
    req.options.rotation_deg = static_cast<double>(rotIdx * 90);
    req.options.mirror_bottom = m_mirrorChk && m_mirrorChk->GetValue();
    req.options.copy_tracks   = !m_copyTrkChk || m_copyTrkChk->GetValue();
    req.options.copy_vias     = !m_copyViaChk || m_copyViaChk->GetValue();
    req.options.copy_zones    = !m_copyZoneChk || m_copyZoneChk->GetValue();
    req.options.sync_silk     = !m_syncSilkChk || m_syncSilkChk->GetValue();
    req.options.create_group  = !m_groupChk || m_groupChk->GetValue();
    req.also_group_source     = req.options.create_group;
    for (const auto& fp : req.tpl.footprints)
        req.source_refs.push_back(fp.ref);

    std::string statusMsg;
    if (m_onApply(req, statusMsg))
    {
        EndModal(wxID_OK);
    }
    else
    {
        ShowSequoiaNotice(this, "模块化复用失败",
                          statusMsg.empty() ? "复用执行失败。" : statusMsg, SequoiaDialogIcon::Warning);
    }
}

void LixteenModularLayoutDialog::onApplyLibraryTemplate()
{
    if (m_selectedLibIdx < 0 || m_selectedLibIdx >= static_cast<int>(m_filteredLibTemplates.size()) || !m_onApply)
        return;

    ModularApplyRequest req;
    req.tpl = m_filteredLibTemplates[m_selectedLibIdx];
    for (size_t i = 0; i < m_libMatches.size(); ++i)
    {
        if (m_libMatchList->IsChecked(static_cast<unsigned>(i)))
            req.matches.push_back(m_libMatches[i]);
    }
    if (req.matches.empty())
    {
        ShowSequoiaNotice(this, "无法套用", "当前 PCB 中未匹配到该模块对应的电路器件实例。", SequoiaDialogIcon::Info);
        return;
    }

    const int arrIdx = m_libArrangeSeg ? m_libArrangeSeg->GetSelectedIndex() : 0;
    req.options.arrange_mode = (arrIdx == 1) ? ModularArrangeMode::RowArray
                             : (arrIdx == 2) ? ModularArrangeMode::Grid2D
                                             : ModularArrangeMode::InPlaceOnAnchor;
    req.options.origin_x_mm  = m_ctx.board_center_x_mm;
    req.options.origin_y_mm  = m_ctx.board_center_y_mm;
    req.options.gap_mm       = 4.0;
    req.options.copy_tracks  = true;
    req.options.copy_vias    = true;
    req.options.copy_zones   = true;
    req.options.sync_silk    = true;
    req.options.create_group = true;

    std::string statusMsg;
    if (m_onApply(req, statusMsg))
    {
        EndModal(wxID_OK);
    }
    else
    {
        ShowSequoiaNotice(this, "套用模块失败",
                          statusMsg.empty() ? "模块套用失败。" : statusMsg, SequoiaDialogIcon::Warning);
    }
}

}  // namespace lixteen::wb
