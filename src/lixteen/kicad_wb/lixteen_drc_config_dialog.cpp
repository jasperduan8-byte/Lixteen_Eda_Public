#include "kicad_wb/lixteen_drc_config_dialog.h"
#include "kicad_wb/lixteen_mac_widgets.h"

#include <lixteen_theme_bridge.h>

#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/display.h>
#include <wx/graphics.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stdpaths.h>
#include <wx/stattext.h>
#include <wx/wrapsizer.h>
#include <wx/wupdlock.h>

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>

namespace lixteen::wb
{

class LixteenDrcConfigDialog::TriStateBox final : public wxPanel
{
public:
    enum class State
    {
        None = 0,
        Partial,
        All
    };

    TriStateBox(wxWindow* aParent, bool aDark, std::function<void()> aOnClick)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_dark(aDark)
        , m_onClick(std::move(aOnClick))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(16, 16)));
        SetMaxSize(FromDIP(wxSize(16, 16)));
        SetCursor(wxCursor(wxCURSOR_HAND));
        Bind(wxEVT_PAINT, &TriStateBox::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            if (m_onClick) m_onClick();
        });
    }

    void SetState(State aState)
    {
        if (m_state != aState)
        {
            m_state = aState;
            Refresh(false);
        }
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        if (sz.x <= 2 || sz.y <= 2) return;

        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.subBarBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const bool filled = (m_state != State::None);
        gc->SetBrush(wxBrush(filled ? pal.accent : pal.surfaceBg));
        gc->SetPen(wxPen(filled ? pal.accent : pal.hairline, 1.2));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(4));

        if (m_state == State::All)
        {
            gc->SetPen(wxPen(*wxWHITE, 1.8, wxPENSTYLE_SOLID));
            wxGraphicsPath p = gc->CreatePath();
            p.MoveToPoint(sz.x * 0.24, sz.y * 0.52);
            p.AddLineToPoint(sz.x * 0.44, sz.y * 0.72);
            p.AddLineToPoint(sz.x * 0.78, sz.y * 0.30);
            gc->StrokePath(p);
        }
        else if (m_state == State::Partial)
        {
            gc->SetPen(wxPen(*wxWHITE, 2.0, wxPENSTYLE_SOLID));
            gc->StrokeLine(sz.x * 0.25, sz.y * 0.5, sz.x * 0.75, sz.y * 0.5);
        }
    }

    bool                  m_dark = true;
    State                 m_state = State::All;
    std::function<void()> m_onClick;
};

class LixteenDrcConfigDialog::RuleChipBtn final : public wxPanel
{
public:
    RuleChipBtn(wxWindow*             aParent,
                const std::string&    aLabel,
                const std::string&    aTooltip,
                bool                  aDark,
                bool                  aChecked,
                std::function<void()> aOnClick)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_label(wxString::FromUTF8(aLabel))
        , m_dark(aDark)
        , m_checked(aChecked)
        , m_onClick(std::move(aOnClick))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        if (!aTooltip.empty())
            SetToolTip(wxString::FromUTF8(aTooltip));

        wxInfoDC dc(this);
        dc.SetFont(LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD));
        int tw = 0, th = 0;
        dc.GetTextExtent(m_label, &tw, &th);
        const int w = tw + FromDIP(30);
        const int h = std::max(FromDIP(24), th + FromDIP(9));
        SetMinSize(wxSize(w, h));
        SetSize(wxSize(w, h));

        Bind(wxEVT_PAINT, &RuleChipBtn::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hover = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hover = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            if (m_onClick) m_onClick();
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

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        if (sz.x <= 2 || sz.y <= 2) return;

        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.subBarBg));
        dc.Clear();

        wxColour bg     = m_checked ? pal.accentSoftBg : (m_hover ? pal.btnHoverBg : pal.surfaceBg);
        wxColour border = m_checked ? pal.accent : pal.hairline;
        wxColour fg     = m_checked ? pal.accent : (m_hover ? pal.textPrimary : pal.textSecondary);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        gc->SetBrush(wxBrush(bg));
        gc->SetPen(wxPen(border, m_checked ? 1.15 : 0.9));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(6));

        // Mini check square
        const double bs = static_cast<double>(FromDIP(11));
        const double bx = static_cast<double>(FromDIP(6));
        const double by = (sz.y - bs) * 0.5;
        gc->SetBrush(wxBrush(m_checked ? pal.accent : pal.subBarBg));
        gc->SetPen(wxPen(m_checked ? pal.accent : pal.hairline, 1.0));
        gc->DrawRoundedRectangle(bx, by, bs, bs, FromDIP(3));

        if (m_checked)
        {
            gc->SetPen(wxPen(*wxWHITE, 1.5, wxPENSTYLE_SOLID));
            wxGraphicsPath ck = gc->CreatePath();
            ck.MoveToPoint(bx + bs * 0.22, by + bs * 0.52);
            ck.AddLineToPoint(bx + bs * 0.44, by + bs * 0.74);
            ck.AddLineToPoint(bx + bs * 0.80, by + bs * 0.28);
            gc->StrokePath(ck);
        }

        gc.reset();

        wxFont f = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL,
                                       m_checked ? wxFONTWEIGHT_SEMIBOLD : wxFONTWEIGHT_NORMAL);
        f = LixteenScaleFontForMemoryDC(this, dc, f);
        dc.SetFont(f);
        dc.SetTextForeground(fg);
        int tw = 0, th = 0;
        dc.GetTextExtent(m_label, &tw, &th);
        dc.DrawText(m_label,
                    static_cast<int>(std::lround(bx + bs + FromDIP(5))),
                    std::max(0, (sz.y - th) / 2));
    }

    wxString              m_label;
    bool                  m_dark    = true;
    bool                  m_checked = true;
    bool                  m_hover   = false;
    std::function<void()> m_onClick;
};

std::filesystem::path LixteenDrcConfigDialog::ResolveDrcProfilePath(
    const std::filesystem::path& aProjectFileOrDir)
{
    std::error_code ec;
    if (!aProjectFileOrDir.empty())
    {
        if (std::filesystem::is_directory(aProjectFileOrDir, ec))
        {
            for (const auto& entry : std::filesystem::directory_iterator(aProjectFileOrDir, ec))
            {
                if (!ec && entry.is_regular_file(ec) && entry.path().extension() == ".kicad_pro")
                {
                    auto p = entry.path();
                    p.replace_extension(".lixteen_drc_profile.json");
                    return p;
                }
            }
            return aProjectFileOrDir / ".lixteen_drc_profile.json";
        }

        const auto parentDir = aProjectFileOrDir.parent_path();
        const auto stem      = aProjectFileOrDir.stem().string();
        if (!parentDir.empty() && !stem.empty())
            return parentDir / (stem + ".lixteen_drc_profile.json");
    }

    const wxString userDataDir = wxStandardPaths::Get().GetUserDataDir();
    if (!userDataDir.IsEmpty())
        return std::filesystem::path(userDataDir.ToStdWstring()) / "drc_run_profile.json";
    return {};
}

bool LixteenDrcConfigDialog::LoadPersistedProfile(lixteen::pcb::DrcRunProfile& aOutProfile,
                                                  const std::filesystem::path& aProjectFileOrDir)
{
    auto tryRead = [&](const std::filesystem::path& p) -> bool {
        if (p.empty())
            return false;
        std::error_code ec;
        if (!std::filesystem::exists(p, ec) || !std::filesystem::is_regular_file(p, ec))
            return false;
        std::ifstream ifs(p, std::ios::binary);
        if (!ifs.is_open())
            return false;
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const std::string raw = ss.str();
        if (raw.empty())
            return false;
        aOutProfile = lixteen::pcb::DeserializeDrcRunProfileJson(raw);
        return true;
    };

    if (!aProjectFileOrDir.empty() && tryRead(ResolveDrcProfilePath(aProjectFileOrDir)))
        return true;
    return tryRead(ResolveDrcProfilePath({}));
}

bool LixteenDrcConfigDialog::SavePersistedProfile(const lixteen::pcb::DrcRunProfile& aProfile,
                                                  const std::filesystem::path&       aProjectFileOrDir)
{
    const std::filesystem::path dst = ResolveDrcProfilePath(aProjectFileOrDir);
    if (dst.empty())
        return false;

    std::error_code ec;
    if (!dst.parent_path().empty())
        std::filesystem::create_directories(dst.parent_path(), ec);

    std::ofstream ofs(dst, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
        return false;

    const std::string payload = lixteen::pcb::SerializeDrcRunProfileJson(aProfile);
    ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    return ofs.good();
}

LixteenDrcConfigDialog::LixteenDrcConfigDialog(wxWindow*                          aParent,
                                               const lixteen::pcb::DrcRunProfile& aInitialProfile,
                                               bool                               aDark,
                                               const std::filesystem::path&       aProjectFileOrDir)
    : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("运行 PCB 设计规则检查 (DRC)"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , m_dark(aDark)
    , m_projectPath(aProjectFileOrDir)
    , m_profile(aInitialProfile)
{
    if (!m_projectPath.empty())
        LoadPersistedProfile(m_profile, m_projectPath);
    const auto quickProf = lixteen::pcb::MakeQuickRoutingDrcProfile();
    const auto stdProf   = lixteen::pcb::MakeStandardDrcProfile();
    if (m_profile.disabled_item_ids.empty() && m_profile.refill_zones)
        m_activePreset = 2;
    else if (m_profile.disabled_item_ids == stdProf.disabled_item_ids && m_profile.refill_zones)
        m_activePreset = 1;
    else if (m_profile.disabled_item_ids == quickProf.disabled_item_ids && !m_profile.refill_zones)
        m_activePreset = 0;
    else
        m_activePreset = -1;

    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    SetBackgroundColour(pal.chromeBg);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header Card
    auto* hdrBar = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    hdrBar->SetBackgroundColour(pal.surfaceBg);
    auto* hdrSz = new wxBoxSizer(wxVERTICAL);

    auto* titleLbl = new wxStaticText(hdrBar, wxID_ANY, wxString::FromUTF8("运行 PCB 设计规则检查 (DRC)"));
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    titleLbl->SetForegroundColour(pal.textPrimary);
    titleLbl->SetBackgroundColour(pal.surfaceBg);
    hdrSz->Add(titleLbl, 0, wxBOTTOM, FromDIP(2));

    auto* subLbl = new wxStaticText(
        hdrBar, wxID_ANY,
        wxString::FromUTF8("勾选本次运行范围（不影响板卡永久规则）· 运行完毕自动关闭并同步到左侧「PCB 检查」栏"));
    LixteenSetWindowFontRole(subLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    subLbl->SetForegroundColour(pal.textSecondary);
    subLbl->SetBackgroundColour(pal.surfaceBg);
    hdrSz->Add(subLbl, 0);

    auto* hdrPad = new wxBoxSizer(wxVERTICAL);
    hdrPad->Add(hdrSz, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
    hdrBar->SetSizer(hdrPad);
    root->Add(hdrBar, 0, wxEXPAND);

    // 2. Presets + Pre-run Options Bar
    auto* topCard = new MacCardPanel(this, 12);
    topCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* topSz = new wxBoxSizer(wxVERTICAL);

    auto* preRow = new wxBoxSizer(wxHORIZONTAL);
    auto* preLbl = new wxStaticText(topCard, wxID_ANY, wxString::FromUTF8("场景预设:"));
    LixteenSetWindowFontRole(preLbl, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_BOLD);
    preLbl->SetForegroundColour(pal.textSecondary);
    preLbl->SetBackgroundColour(pal.surfaceBg);
    preRow->Add(preLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    auto makePresetBtn = [&](const char* aLbl, int aIdx) -> MacToolbarButton* {
        auto* b = new MacToolbarButton(topCard, wxID_ANY, wxString::FromUTF8(aLbl),
                                       MacIconId::None, MacButtonVariant::Capsule);
        b->SetUseParentBg(true);
        b->SetMinHeightDip(25);
        b->ApplyTheme(m_dark);
        b->Bind(wxEVT_BUTTON, [this, aIdx](wxCommandEvent&) { applyPreset(aIdx); });
        return b;
    };
    m_presetQuickBtn = makePresetBtn("布线速查", 0);
    m_presetStdBtn   = makePresetBtn("标准检查（推荐）", 1);
    m_presetFullBtn  = makePresetBtn("投产全检", 2);
    preRow->Add(m_presetQuickBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    preRow->Add(m_presetStdBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    preRow->Add(m_presetFullBtn, 0, wxALIGN_CENTER_VERTICAL);
    preRow->AddStretchSpacer(1);

    m_selCountLbl = new wxStaticText(topCard, wxID_ANY, wxString::FromUTF8("已选 18 / 19 项"));
    LixteenSetWindowFontRole(m_selCountLbl, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_BOLD);
    m_selCountLbl->SetForegroundColour(pal.accent);
    m_selCountLbl->SetBackgroundColour(pal.surfaceBg);
    preRow->Add(m_selCountLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    auto* selAllBtn = new MacToolbarButton(topCard, wxID_ANY, wxString::FromUTF8("全选"),
                                           MacIconId::None, MacButtonVariant::Ghost);
    selAllBtn->SetUseParentBg(true);
    selAllBtn->SetMinHeightDip(23);
    selAllBtn->ApplyTheme(m_dark);
    selAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_profile.disabled_item_ids.clear();
        m_activePreset = 2;
        syncUiFromProfile();
    });

    auto* selNoneBtn = new MacToolbarButton(topCard, wxID_ANY, wxString::FromUTF8("清空"),
                                            MacIconId::None, MacButtonVariant::Ghost);
    selNoneBtn->SetUseParentBg(true);
    selNoneBtn->SetMinHeightDip(23);
    selNoneBtn->ApplyTheme(m_dark);
    selNoneBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        for (const auto& it : lixteen::pcb::GetDrcCheckItems())
            m_profile.disabled_item_ids.insert(it.id);
        m_activePreset = -1;
        syncUiFromProfile();
    });
    preRow->Add(selAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));
    preRow->Add(selNoneBtn, 0, wxALIGN_CENTER_VERTICAL);
    topSz->Add(preRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    auto* optRow = new wxBoxSizer(wxHORIZONTAL);
    m_cbRefillZones = new wxCheckBox(topCard, wxID_ANY, wxString::FromUTF8("运行前重新填充所有动态覆铜"));
    m_cbRefillZones->SetForegroundColour(pal.textPrimary);
    m_cbRefillZones->SetBackgroundColour(pal.surfaceBg);
    LixteenSetWindowFontRole(m_cbRefillZones, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    m_cbRefillZones->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        m_profile.refill_zones = m_cbRefillZones->GetValue();
    });

    m_cbAllTrackErr = new wxCheckBox(topCard, wxID_ANY, wxString::FromUTF8("报告单根走线的全部违规点（不合并）"));
    m_cbAllTrackErr->SetForegroundColour(pal.textPrimary);
    m_cbAllTrackErr->SetBackgroundColour(pal.surfaceBg);
    LixteenSetWindowFontRole(m_cbAllTrackErr, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    m_cbAllTrackErr->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        m_profile.report_all_track_errors = m_cbAllTrackErr->GetValue();
    });
    optRow->Add(m_cbRefillZones, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(20));
    optRow->Add(m_cbAllTrackErr, 0, wxALIGN_CENTER_VERTICAL);
    topSz->Add(optRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_coverageHintLbl = new wxStaticText(
        topCard, wxID_ANY,
        wxString::FromUTF8(lixteen::pcb::FormatDrcCoverageSummary(m_profile)),
        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    LixteenSetWindowFontRole(m_coverageHintLbl, LIXTEEN_FONT_ROLE::CAPTION);
    m_coverageHintLbl->SetForegroundColour(pal.textSecondary);
    m_coverageHintLbl->SetBackgroundColour(pal.surfaceBg);
    topSz->Add(m_coverageHintLbl, 0, wxEXPAND);

    auto* topPad = new wxBoxSizer(wxVERTICAL);
    topPad->Add(topSz, 1, wxEXPAND | wxALL, FromDIP(10));
    topCard->SetSizer(topPad);
    root->Add(topCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    // 3. HiDPI-safe vertically scrollable 2x3 Grid of 6 Rule Groups (100% reachable at 150%/200% DPI & 1366x768)
    m_groupsScroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                          wxNO_BORDER | wxVSCROLL | wxCLIP_CHILDREN);
    m_groupsScroll->SetBackgroundColour(pal.chromeBg);
    m_groupsScroll->SetScrollRate(0, FromDIP(14));

    auto* grid = new wxFlexGridSizer(3, 2, FromDIP(9), FromDIP(9));
    grid->AddGrowableCol(0, 1);
    grid->AddGrowableCol(1, 1);

    const auto& allGroups = lixteen::pcb::GetDrcCheckGroups();
    const auto& allItems  = lixteen::pcb::GetDrcCheckItems();

    for (const auto& grp : allGroups)
    {
        auto* card = new MacCardPanel(m_groupsScroll, 12);
        card->SetCardColours(pal.subBarBg, pal.hairline);
        auto* cardSz = new wxBoxSizer(wxVERTICAL);

        GroupWidgets gw;
        gw.group_id = grp.id;

        auto* gHdr = new wxBoxSizer(wxHORIZONTAL);
        const std::string gidCopy = grp.id;
        gw.tri_box = new TriStateBox(card, m_dark, [this, gidCopy]() {
            bool allOn = true;
            for (const auto& it : lixteen::pcb::GetDrcCheckItems())
            {
                if (it.group_id == gidCopy && !m_profile.IsItemEnabled(it.id))
                {
                    allOn = false;
                    break;
                }
            }
            for (const auto& it : lixteen::pcb::GetDrcCheckItems())
            {
                if (it.group_id == gidCopy)
                    m_profile.SetItemEnabled(it.id, !allOn);
            }
            m_activePreset = -1;
            syncUiFromProfile();
        });
        auto* gTitle = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(grp.title_zh));
        LixteenSetWindowFontRole(gTitle, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
        gTitle->SetForegroundColour(pal.textPrimary);
        gTitle->SetBackgroundColour(pal.subBarBg);
        gTitle->SetCursor(wxCursor(wxCURSOR_HAND));
        gTitle->Bind(wxEVT_LEFT_DOWN, [this, gidCopy](wxMouseEvent&) {
            bool allOn = true;
            for (const auto& it : lixteen::pcb::GetDrcCheckItems())
                if (it.group_id == gidCopy && !m_profile.IsItemEnabled(it.id)) allOn = false;
            for (const auto& it : lixteen::pcb::GetDrcCheckItems())
                if (it.group_id == gidCopy) m_profile.SetItemEnabled(it.id, !allOn);
            m_activePreset = -1;
            syncUiFromProfile();
        });

        gw.count_lbl = new wxStaticText(card, wxID_ANY, wxS("0/0"));
        LixteenSetWindowFontRole(gw.count_lbl, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD);
        gw.count_lbl->SetForegroundColour(pal.textSecondary);
        gw.count_lbl->SetBackgroundColour(pal.subBarBg);

        gHdr->Add(gw.tri_box, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(7));
        gHdr->Add(gTitle, 1, wxALIGN_CENTER_VERTICAL);
        gHdr->Add(gw.count_lbl, 0, wxALIGN_CENTER_VERTICAL);
        cardSz->Add(gHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* wrap = new wxWrapSizer(wxHORIZONTAL);
        for (const auto& it : allItems)
        {
            if (it.group_id != grp.id) continue;
            const std::string iidCopy = it.id;
            auto* chip = new RuleChipBtn(card, it.label_zh, it.tooltip_zh, m_dark,
                                         m_profile.IsItemEnabled(it.id),
                                         [this, iidCopy]() {
                                             m_profile.SetItemEnabled(iidCopy, !m_profile.IsItemEnabled(iidCopy));
                                             m_activePreset = -1;
                                             syncUiFromProfile();
                                         });
            wrap->Add(chip, 0, wxRIGHT | wxBOTTOM, FromDIP(6));
            gw.item_ids.push_back(it.id);
            gw.chips.push_back(chip);
        }
        cardSz->Add(wrap, 1, wxEXPAND);

        auto* cardPad = new wxBoxSizer(wxVERTICAL);
        cardPad->Add(cardSz, 1, wxEXPAND | wxALL, FromDIP(10));
        card->SetSizer(cardPad);
        grid->Add(card, 1, wxEXPAND);
        m_groupWidgets.push_back(std::move(gw));
    }

    auto* scrollPad = new wxBoxSizer(wxVERTICAL);
    scrollPad->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
    m_groupsScroll->SetSizer(scrollPad);
    m_groupsScroll->FitInside();
    auto inScrollResize = std::make_shared<bool>(false);
    m_groupsScroll->Bind(wxEVT_SIZE, [this, inScrollResize](wxSizeEvent& aEvt) {
        aEvt.Skip();
        if (*inScrollResize || !m_groupsScroll || m_groupsScroll->IsBeingDeleted())
            return;
        *inScrollResize = true;
        syncGroupsScrollLayout();
        *inScrollResize = false;
    });
    root->Add(m_groupsScroll, 1, wxEXPAND);

    // 4. Footer Action Strip
    auto* footBar = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    footBar->SetBackgroundColour(pal.surfaceBg);
    auto* footSz = new wxBoxSizer(wxHORIZONTAL);

    auto* rulesBtn = new MacToolbarButton(footBar, wxID_ANY, wxString::FromUTF8("编辑设计规则与容限..."),
                                          MacIconId::None, MacButtonVariant::Capsule);
    rulesBtn->SetUseParentBg(true);
    rulesBtn->SetMinHeightDip(28);
    rulesBtn->ApplyTheme(m_dark);
    rulesBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        SavePersistedProfile(m_profile, m_projectPath);
        m_resultAction = ResultAction::OpenBoardRules;
        EndModal(wxID_OK);
    });

    auto* clearBtn = new MacToolbarButton(footBar, wxID_ANY, wxString::FromUTF8("清除标记"),
                                          MacIconId::DeleteEraser, MacButtonVariant::DangerSoft);
    clearBtn->SetUseParentBg(true);
    clearBtn->SetMinHeightDip(28);
    clearBtn->ApplyTheme(m_dark);
    clearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_resultAction = ResultAction::ClearMarkers;
        EndModal(wxID_OK);
    });

    auto* cancelBtn = new MacToolbarButton(footBar, wxID_ANY, wxString::FromUTF8("取消"),
                                           MacIconId::None, MacButtonVariant::Capsule);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(28);
    cancelBtn->SetMinSize(FromDIP(wxSize(68, 28)));
    cancelBtn->ApplyTheme(m_dark);
    cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_resultAction = ResultAction::Cancel;
        EndModal(wxID_CANCEL);
    });

    auto* runBtn = new MacToolbarButton(footBar, wxID_ANY, wxString::FromUTF8("开始运行 DRC"),
                                        MacIconId::RuleCheck, MacButtonVariant::PrimaryAccent);
    runBtn->SetUseParentBg(true);
    runBtn->SetMinHeightDip(28);
    runBtn->SetMinSize(FromDIP(wxSize(124, 28)));
    runBtn->ApplyTheme(m_dark);
    runBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (lixteen::pcb::CountEnabledDrcItems(m_profile) == 0)
            return;
        SavePersistedProfile(m_profile, m_projectPath);
        m_resultAction = ResultAction::RunDrc;
        EndModal(wxID_OK);
    });

    footSz->Add(rulesBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    footSz->Add(clearBtn, 0, wxALIGN_CENTER_VERTICAL);
    footSz->AddStretchSpacer(1);
    footSz->Add(cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    footSz->Add(runBtn, 0, wxALIGN_CENTER_VERTICAL);

    auto* footPad = new wxBoxSizer(wxVERTICAL);
    footPad->Add(footSz, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
    footBar->SetSizer(footPad);
    root->Add(footBar, 0, wxEXPAND);

    SetSizer(root);
    ApplyMacWindowTitlebarTheme(this, pal.dark);
    SyncWindowSubtreeExplorerTheme(this, pal.dark);
    LixteenApplyUiFontToWindowTree(this);
    Bind(wxEVT_SHOW, [this](wxShowEvent& aEvt) {
        aEvt.Skip();
        if (aEvt.IsShown())
        {
            const MacThemePalette showPal = GetMacPalette(LixteenGetActiveThemeMode());
            ApplyMacWindowTitlebarTheme(this, showPal.dark);
        }
    });

    syncUiFromProfile();

    int dispIdx = aParent ? wxDisplay::GetFromWindow(aParent) : 0;
    if (dispIdx == wxNOT_FOUND)
        dispIdx = 0;
    wxDisplay    disp(static_cast<unsigned>(dispIdx));
    const wxRect workArea   = disp.GetClientArea();
    const int    maxClientW = std::max(FromDIP(520), static_cast<int>(workArea.GetWidth() * 0.92));
    const int    maxClientH = std::max(FromDIP(360), static_cast<int>(workArea.GetHeight() * 0.86));
    const int    minW       = std::min(FromDIP(660), maxClientW);
    const int    minH       = std::min(FromDIP(460), maxClientH);
    SetMinSize(wxSize(minW, minH));

    const int initW    = std::min(FromDIP(740), maxClientW);
    const int desiredH = std::max(FromDIP(600), root->GetMinSize().y);
    const int initH    = std::clamp(std::min(desiredH, maxClientH), minH, maxClientH);
    SetClientSize(wxSize(initW, initH));
    Layout();
    syncGroupsScrollLayout();
    CentreOnParent();
}

void LixteenDrcConfigDialog::syncGroupsScrollLayout()
{
    if (!m_groupsScroll || m_groupsScroll->IsBeingDeleted())
        return;
    wxSizer* sz = m_groupsScroll->GetSizer();
    if (!sz)
        return;

#ifndef __WXOSX__
    wxWindowUpdateLocker lock(m_groupsScroll);
#endif
    const auto view = m_groupsScroll->GetViewStart();
    const wxSize csz = m_groupsScroll->GetClientSize();
    if (csz.x <= 32)
    {
        m_groupsScroll->FitInside();
        return;
    }

    // Clamp virtual width strictly to client width so wxWrapSizer wraps chips cleanly across the 2 columns
    // and only vertical scrolling activates when height is constrained (e.g. 150%/200% DPI or 1366x768).
    m_groupsScroll->SetVirtualSize(csz.x, csz.y);
    m_groupsScroll->Layout();
    const int minH    = sz->GetMinSize().y;
    const int targetH = std::max(minH, csz.y);
    if (m_groupsScroll->GetVirtualSize().x != csz.x || m_groupsScroll->GetVirtualSize().y != targetH)
    {
        m_groupsScroll->SetVirtualSize(csz.x, targetH);
        const wxSize csz2 = m_groupsScroll->GetClientSize();
        if (csz2.x > 32 && csz2.x != csz.x)
        {
            m_groupsScroll->SetVirtualSize(csz2.x, csz2.y);
            m_groupsScroll->Layout();
            m_groupsScroll->SetVirtualSize(csz2.x, std::max(sz->GetMinSize().y, csz2.y));
        }
    }
    m_groupsScroll->Layout();
    m_groupsScroll->Scroll(view.x, view.y);
}

void LixteenDrcConfigDialog::applyPreset(int aPresetIdx)
{
    m_activePreset = aPresetIdx;
    if (aPresetIdx == 0) m_profile = lixteen::pcb::MakeQuickRoutingDrcProfile();
    else if (aPresetIdx == 1) m_profile = lixteen::pcb::MakeStandardDrcProfile();
    else m_profile = lixteen::pcb::MakeTapeoutFullDrcProfile();
    syncUiFromProfile();
}

void LixteenDrcConfigDialog::syncUiFromProfile()
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    if (m_cbRefillZones) m_cbRefillZones->SetValue(m_profile.refill_zones);
    if (m_cbAllTrackErr) m_cbAllTrackErr->SetValue(m_profile.report_all_track_errors);

    for (auto& gw : m_groupWidgets)
    {
        size_t onCnt = 0;
        for (size_t i = 0; i < gw.item_ids.size(); ++i)
        {
            const bool en = m_profile.IsItemEnabled(gw.item_ids[i]);
            if (en) ++onCnt;
            if (gw.chips[i]) gw.chips[i]->SetChecked(en);
        }
        if (gw.tri_box)
        {
            const auto st = (onCnt == 0) ? TriStateBox::State::None
                                         : (onCnt == gw.item_ids.size() ? TriStateBox::State::All
                                                                        : TriStateBox::State::Partial);
            gw.tri_box->SetState(st);
        }
        if (gw.count_lbl)
        {
            gw.count_lbl->SetLabel(wxString::Format("%zu/%zu", onCnt, gw.item_ids.size()));
            gw.count_lbl->SetForegroundColour(onCnt == gw.item_ids.size() ? pal.accent : pal.textSecondary);
        }
    }

    const size_t en        = lixteen::pcb::CountEnabledDrcItems(m_profile);
    const size_t tot       = lixteen::pcb::GetDrcCheckItems().size();
    const bool   hasParity = lixteen::pcb::IsDrcSchematicParityEnabled(m_profile);
    const std::string cov  = lixteen::pcb::FormatDrcCoverageSummary(m_profile);

    if (m_selCountLbl)
    {
        m_selCountLbl->SetLabel(wxString::FromUTF8("已选 " + std::to_string(en) + " / " + std::to_string(tot) + " 项"));
        m_selCountLbl->SetForegroundColour((en > 0 && hasParity) ? pal.accent : pal.accentAmber);
        m_selCountLbl->SetToolTip(wxString::FromUTF8(cov));
    }
    if (m_coverageHintLbl)
    {
        std::string hintText = cov;
        if (!hasParity)
            hintText += "（⚠ 未检原理图一致性，网表/漏摆差异将跳过）";
        m_coverageHintLbl->SetLabel(wxString::FromUTF8(hintText));
        m_coverageHintLbl->SetToolTip(wxString::FromUTF8(hintText));
        const wxColour hintFg = (en == tot)
                                    ? pal.accentGreen
                                    : ((!hasParity || en + 1 < tot) ? pal.accentAmber : pal.textSecondary);
        m_coverageHintLbl->SetForegroundColour(hintFg);
    }

    auto setPreStyle = [&](MacToolbarButton* b, bool active) {
        if (!b) return;
        b->SetVariant(active ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        b->SetActive(active);
    };
    setPreStyle(m_presetQuickBtn, m_activePreset == 0);
    setPreStyle(m_presetStdBtn, m_activePreset == 1);
    setPreStyle(m_presetFullBtn, m_activePreset == 2);
    Layout();
    syncGroupsScrollLayout();
    Refresh(false);
}

}  // namespace lixteen::wb
