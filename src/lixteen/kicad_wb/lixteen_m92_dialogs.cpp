#include "kicad_wb/lixteen_m92_dialogs.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/str.h"
#include "lixteen/pcb/component_dnp_policy.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "lixteen/library/naming_standard.h"

#include <common.h>
#include <eda_item.h>
#include <import_gfx/dxf_import_plugin.h>
#include <import_gfx/graphics_import_mgr.h>
#include <import_gfx/graphics_importer.h>
#include <locale_io.h>
#include <trigo.h>

#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/vlbox.h>
#include <wx/weakref.h>

#include <json_common.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace lixteen::wb
{

namespace
{

using lixteen::util::ToLowerAscii;
using lixteen::wb::ParseDoubleOr;
using lixteen::wb::StyleInputCtrl;
using lixteen::wb::Wx;
inline std::string Utf8(const wxString& s) { return lixteen::wb::SafeUtf8(s); }

std::string FmtD(double v, int prec = 2)
{
    if (std::abs(v) < 1e-6) v = 0.0;
    std::ostringstream os;
    os << std::fixed << std::setprecision(prec) << v;
    return os.str();
}

inline void StyleStaticTextsRecursive(wxWindow* root, const MacThemePalette& pal)
{
    lixteen::wb::StyleTextsRecursive(root, pal, /*aSyncStaticTextBg=*/false);
}

/// Lightweight GRAPHICS_IMPORTER receiver for previewing any DXF file into OutlinePrimitive2D.
class DxfPreviewCollectorImporter : public GRAPHICS_IMPORTER
{
public:
    std::vector<cad::OutlinePrimitive2D> prims;

    void AddLine(const VECTOR2D& aOrigin, const VECTOR2D& aEnd, const IMPORTED_STROKE&) override
    {
        if (std::hypot(aEnd.x - aOrigin.x, aEnd.y - aOrigin.y) < 1e-4)
            return;
        cad::OutlinePrimitive2D p;
        p.kind  = cad::OutlinePrimitiveKind::Line;
        p.x0_mm = aOrigin.x;
        p.y0_mm = aOrigin.y;
        p.x1_mm = aEnd.x;
        p.y1_mm = aEnd.y;
        prims.push_back(p);
    }

    void AddCircle(const VECTOR2D& aCenter, double aRadius, const IMPORTED_STROKE&,
                   bool, const COLOR4D&) override
    {
        if (aRadius <= 1e-4) return;
        cad::OutlinePrimitive2D p;
        p.kind      = cad::OutlinePrimitiveKind::Circle;
        p.xm_mm     = aCenter.x;
        p.ym_mm     = aCenter.y;
        p.radius_mm = aRadius;
        prims.push_back(p);
    }

    void AddArc(const VECTOR2D& aCenter, const VECTOR2D& aStart, const EDA_ANGLE& aAngle,
                const IMPORTED_STROKE&) override
    {
        VECTOR2D end = aStart;
        VECTOR2D mid = aStart;
        RotatePoint(end, aCenter, -aAngle);
        RotatePoint(mid, aCenter, -aAngle / 2.0);
        cad::OutlinePrimitive2D p;
        p.kind  = cad::OutlinePrimitiveKind::Arc;
        p.x0_mm = aStart.x;
        p.y0_mm = aStart.y;
        p.xm_mm = mid.x;
        p.ym_mm = mid.y;
        p.x1_mm = end.x;
        p.y1_mm = end.y;
        prims.push_back(p);
    }

    void AddPolygon(const std::vector<VECTOR2D>& aVertices, const IMPORTED_STROKE& aStroke,
                    bool, const COLOR4D&) override
    {
        if (aVertices.size() < 2) return;
        for (size_t i = 0; i < aVertices.size(); ++i)
        {
            const VECTOR2D& a = aVertices[i];
            const VECTOR2D& b = aVertices[(i + 1) % aVertices.size()];
            AddLine(a, b, aStroke);
        }
    }

    void AddText(const VECTOR2D&, const wxString&, double, double, double, double,
                 GR_TEXT_H_ALIGN_T, GR_TEXT_V_ALIGN_T, const COLOR4D&) override
    {
    }

    void AddSpline(const VECTOR2D& aStart, const VECTOR2D& aC1, const VECTOR2D& aC2,
                   const VECTOR2D& aEnd, const IMPORTED_STROKE& aStroke) override
    {
        // Tessellate cubic Bezier into 8 smooth chords for outline preview & chaining
        constexpr int kSteps = 8;
        VECTOR2D prev = aStart;
        for (int i = 1; i <= kSteps; ++i)
        {
            const double t  = static_cast<double>(i) / kSteps;
            const double mt = 1.0 - t;
            const VECTOR2D pt(
                mt * mt * mt * aStart.x + 3.0 * mt * mt * t * aC1.x + 3.0 * mt * t * t * aC2.x + t * t * t * aEnd.x,
                mt * mt * mt * aStart.y + 3.0 * mt * mt * t * aC1.y + 3.0 * mt * t * t * aC2.y + t * t * t * aEnd.y);
            AddLine(prev, pt, aStroke);
            prev = pt;
        }
    }
};

}  // namespace

// ============================================================================
// QuickSwapCandidateListBox (Virtual Owner-Drawn SQLite BOM Candidate List)
// ============================================================================
class QuickSwapCandidateListBox : public wxVListBox
{
public:
    QuickSwapCandidateListBox(wxWindow* aParent,
                              const std::vector<library::PartRecord>* aRows,
                              std::function<void(size_t)> aOnSelect,
                              std::function<void(size_t)> aOnDClick,
                              bool aDark)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_rows(aRows)
        , m_onSelect(std::move(aOnSelect))
        , m_onDClick(std::move(aOnDClick))
        , m_dark(aDark)
    {
        SetMinSize(FromDIP(wxSize(520, 170)));
        Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
            const int sel = GetSelection();
            if (sel >= 0 && m_onSelect) m_onSelect(static_cast<size_t>(sel));
        });
        Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) {
            const int sel = GetSelection();
            if (sel >= 0)
            {
                if (m_onDClick) m_onDClick(static_cast<size_t>(sel));
                else if (m_onSelect) m_onSelect(static_cast<size_t>(sel));
            }
        });
    }

    void RefreshRows()
    {
        SetItemCount(m_rows ? m_rows->size() : 0);
        Refresh(false);
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        SetBackgroundColour(GetMacPalette(aDark).cardBg);
        Refresh(false);
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(58)); }

    void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const override
    {
        const auto pal = GetMacPalette(m_dark);
        wxColour bg = (n % 2 == 0) ? pal.cardBg
                                   : (m_dark ? wxColour(32, 36, 44) : wxColour(244, 247, 252));
        if (IsSelected(n)) bg = pal.accentSoftBg;
        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(rect);
    }

    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const override
    {
        if (!m_rows || n >= m_rows->size()) return;
        const auto& r   = (*m_rows)[n];
        const auto  pal = GetMacPalette(m_dark);

        const int x0 = rect.x + FromDIP(10);
        const int y1 = rect.y + FromDIP(6);

        wxFont fBold = GetFont();
        fBold.SetWeight(wxFONTWEIGHT_BOLD);
        dc.SetFont(fBold);
        dc.SetTextForeground(pal.textPrimary);
        int th1 = 0, tw1 = 0;
        dc.GetTextExtent(wxS("Ag"), &tw1, &th1);
        const int y2 = y1 + th1 + FromDIP(4);

        std::string title = r.value;
        if (!r.package_code.empty()) title += " · " + r.package_code;
        if (r.voltage_rating_v > 0.0)
        {
            char vb[24]{};
            std::snprintf(vb, sizeof(vb), " · %.4gV", r.voltage_rating_v);
            title += vb;
        }
        if (!r.spec_tag.empty()) title += " · " + r.spec_tag;
        if (r.tolerance_pct > 0.0)
        {
            char tb[24]{};
            std::snprintf(tb, sizeof(tb), " · ±%.3g%%", r.tolerance_pct);
            title += tb;
        }
        if (!r.title.empty()) title += "  (" + r.title + ")";

        // Reserve right badge width so text never collides with LCSC pill
        const int rightReserve = r.lcsc_part.empty() ? FromDIP(12) : FromDIP(130);
        dc.SetClippingRegion(rect.x, rect.y, std::max(FromDIP(100), rect.width - rightReserve), rect.height);
        dc.DrawText(Wx(title), x0, y1);

        const wxFont fSub = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        dc.SetFont(fSub);
        dc.SetTextForeground(pal.textSecondary);
        std::string sub = r.footprint_id + "  |  " + r.mpn + "  |  " + r.manufacturer;
        if (!r.specs.empty()) sub += "  |  " + r.specs;
        dc.DrawText(Wx(sub), x0, y2);
        dc.DestroyClippingRegion();

        if (!r.lcsc_part.empty())
        {
            const wxString badge = Wx(r.lcsc_part + (r.jlcpcb_class == "Basic" ? " · 基础" : ""));
            const wxSize   bsz   = dc.GetTextExtent(badge);
            const int      bx    = rect.GetRight() - bsz.x - FromDIP(16);
            const int      by    = rect.y + FromDIP(7);
            dc.SetBrush(wxBrush(r.jlcpcb_class == "Basic" ? pal.accentGreenSoftBg : pal.accentBlueSoftBg));
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.DrawRoundedRectangle(bx - FromDIP(6), by - FromDIP(2), bsz.x + FromDIP(12), bsz.y + FromDIP(4), 6);
            dc.SetTextForeground(r.jlcpcb_class == "Basic" ? pal.accentGreenSoftFg : pal.accentBlueSoftFg);
            dc.DrawText(badge, bx, by);
        }
    }

private:
    const std::vector<library::PartRecord>* m_rows = nullptr;
    std::function<void(size_t)>             m_onSelect;
    std::function<void(size_t)>             m_onDClick;
    bool                                    m_dark = true;
};

namespace
{

struct QuickSwapCategoryOption
{
    const char* code;
    const char* label;
};

const std::vector<QuickSwapCategoryOption>& QuickSwapCategories()
{
    static const std::vector<QuickSwapCategoryOption> kCats = {
        {"",             "全部类别"},
        {"capacitor",    "电容 (C)"},
        {"resistor",     "电阻 (R)"},
        {"inductor",     "电感/磁珠 (L/FB)"},
        {"discrete",     "二三极管/MOS"},
        {"power_ic",     "电源 IC"},
        {"mcu_mpu",      "MCU / MPU"},
        {"analog_logic", "模拟/逻辑/接口"},
        {"crystal_clock", "晶振"},
        {"connector",    "连接器"},
    };
    return kCats;
}

std::string FormatVoltageNumber(double aV)
{
    if (!(aV > 0.0)) return {};
    char buf[32]{};
    if (std::abs(aV - std::round(aV)) < 0.05)
        std::snprintf(buf, sizeof(buf), "%.0f", std::round(aV));
    else
        std::snprintf(buf, sizeof(buf), "%.1f", aV);
    return std::string(buf);
}

class QuickSwapDebounceHolder : public wxClientData
{
public:
    wxTimer timer;
    bool    needSyncFromFields = false;

    explicit QuickSwapDebounceHolder(wxEvtHandler* aOwner)
        : timer(aOwner)
    {
    }
    ~QuickSwapDebounceHolder() override
    {
        timer.Stop();
    }
};

}  // namespace

// ============================================================================
// LIXTEEN_QUICK_PART_SWAP_DIALOG
// ============================================================================
LIXTEEN_QUICK_PART_SWAP_DIALOG::LIXTEEN_QUICK_PART_SWAP_DIALOG(
    wxWindow*                    aParent,
    LIXTEEN_WORKBENCH_HOST*      aHost,
    LixteenQuickPartSwapPayload& aPayload,
    const std::string&           aBatchTitleOverride)
    : wxDialog(aParent, wxID_ANY,
               wxString::FromUTF8(aBatchTitleOverride.empty()
                                      ? "快速替换器件（自动解析值 / 封装 / 耐压筛选 · 零断线）"
                                      : aBatchTitleOverride),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_payload(aPayload)
    , m_batchTitleOverride(aBatchTitleOverride)
    , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    , m_writeback(aPayload.writeback_to_local_db)
{
    auto* debounceHolder = new QuickSwapDebounceHolder(this);
    SetClientObject(debounceHolder);
    Bind(wxEVT_TIMER, [this, debounceHolder](wxTimerEvent&) {
        if (IsBeingDeleted() || m_syncingFilters) return;
        if (debounceHolder->needSyncFromFields)
        {
            debounceHolder->needSyncFromFields = false;
            syncFiltersFromCurrentFields(true);
        }
        refreshCandidates();
    }, debounceHolder->timer.GetId());

    auto scheduleFilterDebounce = [this, debounceHolder](bool aSyncFromFields, bool aImmediate) {
        if (m_syncingFilters) return;
        if (aSyncFromFields) debounceHolder->needSyncFromFields = true;
        if (aImmediate)
        {
            debounceHolder->timer.Stop();
            if (debounceHolder->needSyncFromFields)
            {
                debounceHolder->needSyncFromFields = false;
                syncFiltersFromCurrentFields(true);
            }
            refreshCandidates();
        }
        else
        {
            debounceHolder->timer.StartOnce(120);
        }
    };

    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header
    {
        auto* hdr = new wxBoxSizer(wxHORIZONTAL);
        auto* col = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(
            this, wxID_ANY,
            Wx(m_batchTitleOverride.empty()
                   ? (m_payload.ref + "  ·  快速替换封装与标准库料号")
                   : m_batchTitleOverride));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
        col->Add(m_titleLbl, 0, wxBOTTOM, FromDIP(2));

        m_subLbl = new wxStaticText(
            this, wxID_ANY,
            Wx("符号: " + m_payload.lib_id + "  (" + std::to_string(std::max(1, m_payload.pin_count))
               + " 引脚)  ·  自动按 Value / 封装 / 耐压 / 介质筛选候选，双击候选直接替换且 100% 保持原连线"));
        LixteenSetWindowFontRole(m_subLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        col->Add(m_subLbl, 0, wxTOP, FromDIP(3));
        hdr->Add(col, 1, wxALIGN_CENTER_VERTICAL);

        m_wireBadge = new MacStatusBadge(this, wxString::FromUTF8("保持全部原连线"), MacBadgeTone::Success, true);
        hdr->Add(m_wireBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
        root->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
    }

    // 2. Quick Package Pills Card
    m_pkgCard = new MacCardPanel(this, 10);
    buildQuickPackagePills();
    root->Add(m_pkgCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 3. Editable Fields Card
    m_fieldsCard = new MacCardPanel(this, 10);
    {
        auto* wrap = new wxBoxSizer(wxVERTICAL);
        auto* grid = new wxFlexGridSizer(0, 4, FromDIP(7), FromDIP(10));
        grid->AddGrowableCol(1, 1);
        grid->AddGrowableCol(3, 1);

        auto addPair = [&](const char* lbl, wxTextCtrl*& ctrl, const std::string& val)
        {
            auto* st = new wxStaticText(m_fieldsCard, wxID_ANY, wxString::FromUTF8(lbl));
            grid->Add(st, 0, wxALIGN_CENTER_VERTICAL);
            ctrl = new wxTextCtrl(m_fieldsCard, wxID_ANY, Wx(val), wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
            ctrl->SetMinSize(FromDIP(wxSize(140, 26)));
            grid->Add(ctrl, 1, wxEXPAND);
        };

        addPair("参数值 Value", m_valCtrl, m_payload.value);
        addPair("标准封装", m_fpCtrl, m_payload.footprint);
        addPair("LCSC 料号", m_lcscCtrl, m_payload.lcsc_part);
        addPair("型号 MPN", m_mpnCtrl, m_payload.mpn);
        addPair("品牌厂商", m_mfrCtrl, m_payload.manufacturer);
        addPair("规格说明", m_specsCtrl, m_payload.specs);

        wrap->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        // One-click Value+Footprint+Voltage rematch + Standard/HD density toggle
        auto* quickSyncRow = new wxBoxSizer(wxHORIZONTAL);
        auto* rematchBtn   = new MacToolbarButton(
            m_fieldsCard, wxID_ANY, wxString::FromUTF8("按 Value+封装+耐压 一键匹配库信息"),
            MacIconId::AiSparkles, MacButtonVariant::TintedAccent);
        rematchBtn->SetMinHeightDip(26);
        rematchBtn->SetToolTip(wxString::FromUTF8("忽略旧料号，严格按当前 Value（含耐压如 22uF 25V）与封装从数据库自动同步 LCSC / MPN / 厂商 / 规格"));
        rematchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host) return;
            const std::string curVal   = m_valCtrl ? Utf8(m_valCtrl->GetValue()) : m_payload.value;
            const std::string curFp    = m_fpCtrl ? Utf8(m_fpCtrl->GetValue()) : m_payload.footprint;
            const std::string curLcsc  = m_lcscCtrl ? Utf8(m_lcscCtrl->GetValue()) : m_payload.lcsc_part;
            const std::string curMpn   = m_mpnCtrl ? Utf8(m_mpnCtrl->GetValue()) : m_payload.mpn;
            const std::string curSpecs = m_specsCtrl ? Utf8(m_specsCtrl->GetValue()) : m_payload.specs;
            const auto rm = m_host->GetPartsDatabase().MatchByValueAndFootprint(
                m_payload.ref.empty() ? m_payload.lib_id : m_payload.ref,
                curVal, curFp, curLcsc, curMpn, m_payload.part_id, curSpecs);
            if (!rm.best_match)
            {
                if (m_statusLbl) m_statusLbl->SetLabel(wxString::FromUTF8("库中暂无「" + curVal + " + " + curFp + "」精确匹配"));
                return;
            }
            const auto* p = rm.best_match;
            if (m_fpCtrl && m_fpCtrl->GetValue().IsEmpty() && !p->footprint_id.empty())
                m_fpCtrl->ChangeValue(Wx(p->footprint_id));
            if (m_lcscCtrl) m_lcscCtrl->ChangeValue(Wx(p->lcsc_part));
            if (m_mpnCtrl) m_mpnCtrl->ChangeValue(Wx(p->mpn));
            if (m_mfrCtrl) m_mfrCtrl->ChangeValue(Wx(p->manufacturer));
            if (m_specsCtrl) m_specsCtrl->ChangeValue(Wx(p->specs));
            m_payload.datasheet_url = p->datasheet_url;
            m_payload.package_code  = p->package_code;
            m_payload.part_id       = p->part_id;
            if (m_statusLbl)
            {
                std::string st = "✓ 已同步最优匹配: " + p->lcsc_part + " (" + p->mpn + ")";
                if (p->voltage_rating_v > 0.0) st += " · " + FormatVoltageNumber(p->voltage_rating_v) + "V";
                if (rm.multiple_ratings_ambiguous) st += " · 存在多耐压可选";
                m_statusLbl->SetLabel(Wx(st));
            }
            syncFiltersFromCurrentFields(true);
            refreshCandidates();
        });
        quickSyncRow->Add(rematchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        auto* hdBtn = new MacToolbarButton(
            m_fieldsCard, wxID_ANY, wxString::FromUTF8("标准 ⇄ 高密 (_HD)"),
            MacIconId::PcbBoard, MacButtonVariant::Capsule);
        hdBtn->SetMinHeightDip(26);
        hdBtn->SetToolTip(wxString::FromUTF8("在当前封装的标准 (N) 与高密度 (_HD) 变体间切换，BOM 导出将自动合并同值同耐压器件"));
        hdBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_fpCtrl) return;
            const std::string cur = Utf8(m_fpCtrl->GetValue());
            if (cur.empty()) return;
            const std::string curTier = library::ExtractFootprintDensityTier(cur);
            const std::string newTier = (curTier == "HD") ? "N" : "HD";
            const std::string nextFp  = library::ApplyFootprintDensitySuffix(cur, newTier);
            m_fpCtrl->ChangeValue(Wx(nextFp));
            if (m_statusLbl)
                m_statusLbl->SetLabel(Wx("✓ 已切换封装密度: " + nextFp + "（BOM 将与同规格标准件合并）"));
            syncFiltersFromCurrentFields(true);
            refreshCandidates();
        });
        quickSyncRow->Add(hdBtn, 0, wxALIGN_CENTER_VERTICAL);
        wrap->Add(quickSyncRow, 0, wxEXPAND | wxALL, FromDIP(10));

        m_fieldsCard->SetSizer(wrap);
    }
    root->Add(m_fieldsCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 4. Smart Multi-Parameter Filter + SQLite BOM Candidate Matcher Card
    m_candCard = new MacCardPanel(this, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);

        // Title + Summary + Reset/Relax buttons
        auto* topR = new wxBoxSizer(wxHORIZONTAL);
        auto* lbl = new wxStaticText(m_candCard, wxID_ANY,
                                     wxString::FromUTF8("智能参数筛选候选（单击套用，双击直接替换）"));
        wxFont bf = lbl->GetFont();
        bf.SetWeight(wxFONTWEIGHT_BOLD);
        lbl->SetFont(bf);
        topR->Add(lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_fltSummaryLbl = new wxStaticText(m_candCard, wxID_ANY, wxEmptyString);
        LixteenSetWindowFontRole(m_fltSummaryLbl, LIXTEEN_FONT_ROLE::CAPTION);
        topR->Add(m_fltSummaryLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_resetFltBtn = new MacToolbarButton(m_candCard, wxID_ANY, wxString::FromUTF8("按当前值重填"),
                                             MacIconId::Refresh, MacButtonVariant::Capsule);
        m_resetFltBtn->SetMinHeightDip(24);
        m_resetFltBtn->Bind(wxEVT_BUTTON, [this, debounceHolder](wxCommandEvent&) {
            debounceHolder->timer.Stop();
            debounceHolder->needSyncFromFields = false;
            syncFiltersFromCurrentFields(true);
            refreshCandidates();
        });
        topR->Add(m_resetFltBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_relaxFltBtn = new MacToolbarButton(m_candCard, wxID_ANY, wxString::FromUTF8("清空筛选"),
                                             MacIconId::None, MacButtonVariant::Ghost);
        m_relaxFltBtn->SetMinHeightDip(24);
        m_relaxFltBtn->Bind(wxEVT_BUTTON, [this, debounceHolder](wxCommandEvent&) {
            debounceHolder->timer.Stop();
            debounceHolder->needSyncFromFields = false;
            m_syncingFilters = true;
            setFilterCategoryIndex(0);
            if (m_fltValCtrl) m_fltValCtrl->ChangeValue(wxEmptyString);
            if (m_fltPkgCtrl) m_fltPkgCtrl->ChangeValue(wxEmptyString);
            setFilterVoltModeIndex(0);
            if (m_fltVoltCtrl) m_fltVoltCtrl->ChangeValue(wxEmptyString);
            if (m_fltSpecCtrl) m_fltSpecCtrl->ChangeValue(wxEmptyString);
            if (m_candSearchCtrl) m_candSearchCtrl->ChangeValue(wxEmptyString);
            m_syncingFilters = false;
            refreshCandidates();
        });
        topR->Add(m_relaxFltBtn, 0, wxALIGN_CENTER_VERTICAL);
        cs->Add(topR, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        // Structured Filter Row: Category | Primary Value | Package | Voltage Mode + Voltage(V) | Dielectric/Spec | Keyword
        auto* fltRow = new wxBoxSizer(wxHORIZONTAL);
        auto addFltLabel = [&](const char* txt) {
            auto* st = new wxStaticText(m_candCard, wxID_ANY, wxString::FromUTF8(txt));
            LixteenSetWindowFontRole(st, LIXTEEN_FONT_ROLE::CAPTION);
            fltRow->Add(st, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
        };

        addFltLabel("类:");
        m_fltCatBtn = new MacToolbarButton(m_candCard, wxID_ANY,
                                           wxString::FromUTF8(QuickSwapCategories().front().label),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_fltCatBtn->SetHasDropdown(true);
        m_fltCatBtn->SetMinHeightDip(24);
        m_fltCatBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_fltCatBtn) return;
            std::vector<LixteenMenuEntry> items;
            const auto& cats = QuickSwapCategories();
            wxWeakRef<LIXTEEN_QUICK_PART_SWAP_DIALOG> selfWeak(this);
            for (size_t i = 0; i < cats.size(); ++i)
            {
                LixteenMenuEntry e;
                e.label     = wxString::FromUTF8(cats[i].label);
                e.checkable = true;
                e.radio     = true;
                e.checked   = (m_fltCatIdx == static_cast<int>(i));
                const int idx = static_cast<int>(i);
                e.action = [selfWeak, idx]() {
                    if (auto* self = selfWeak.get())
                    {
                        self->setFilterCategoryIndex(idx);
                        if (!self->m_syncingFilters) self->refreshCandidates();
                    }
                };
                items.push_back(std::move(e));
            }
            ShowLixteenPopupMenu(m_fltCatBtn, items, wxPoint(0, m_fltCatBtn->GetSize().y + 2));
        });
        fltRow->Add(m_fltCatBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        addFltLabel("值:");
        m_fltValCtrl = new wxTextCtrl(m_candCard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
        m_fltValCtrl->SetMinSize(FromDIP(wxSize(68, 24)));
        m_fltValCtrl->SetHint(wxString::FromUTF8("如 22uF"));
        m_fltValCtrl->Bind(wxEVT_TEXT, [scheduleFilterDebounce](wxCommandEvent&) { scheduleFilterDebounce(false, false); });
        m_fltValCtrl->Bind(wxEVT_TEXT_ENTER, [scheduleFilterDebounce](wxCommandEvent&) { scheduleFilterDebounce(false, true); });
        fltRow->Add(m_fltValCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        addFltLabel("封装:");
        m_fltPkgCtrl = new wxTextCtrl(m_candCard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
        m_fltPkgCtrl->SetMinSize(FromDIP(wxSize(64, 24)));
        m_fltPkgCtrl->SetHint(wxString::FromUTF8("0805"));
        m_fltPkgCtrl->Bind(wxEVT_TEXT, [scheduleFilterDebounce](wxCommandEvent&) { scheduleFilterDebounce(false, false); });
        m_fltPkgCtrl->Bind(wxEVT_TEXT_ENTER, [scheduleFilterDebounce](wxCommandEvent&) { scheduleFilterDebounce(false, true); });
        fltRow->Add(m_fltPkgCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        addFltLabel("耐压:");
        m_fltVoltModeBtn = new MacToolbarButton(m_candCard, wxID_ANY, wxString::FromUTF8("不限"),
                                                MacIconId::None, MacButtonVariant::Capsule);
        m_fltVoltModeBtn->SetHasDropdown(true);
        m_fltVoltModeBtn->SetMinHeightDip(24);
        m_fltVoltModeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_fltVoltModeBtn) return;
            static const char* kVoltLabels[] = {"不限", "精确 =", "至少 ≥"};
            std::vector<LixteenMenuEntry> items;
            wxWeakRef<LIXTEEN_QUICK_PART_SWAP_DIALOG> selfWeak(this);
            for (int i = 0; i < 3; ++i)
            {
                LixteenMenuEntry e;
                e.label     = wxString::FromUTF8(kVoltLabels[i]);
                e.checkable = true;
                e.radio     = true;
                e.checked   = (m_fltVoltModeIdx == i);
                e.action = [selfWeak, i]() {
                    if (auto* self = selfWeak.get())
                    {
                        self->setFilterVoltModeIndex(i);
                        if (!self->m_syncingFilters) self->refreshCandidates();
                    }
                };
                items.push_back(std::move(e));
            }
            ShowLixteenPopupMenu(m_fltVoltModeBtn, items, wxPoint(0, m_fltVoltModeBtn->GetSize().y + 2));
        });
        fltRow->Add(m_fltVoltModeBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));

        m_fltVoltCtrl = new wxTextCtrl(m_candCard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
        m_fltVoltCtrl->SetMinSize(FromDIP(wxSize(48, 24)));
        m_fltVoltCtrl->SetHint(wxString::FromUTF8("25V"));
        m_fltVoltCtrl->Bind(wxEVT_TEXT, [this, scheduleFilterDebounce](wxCommandEvent&) {
            if (m_syncingFilters) return;
            const std::string vt = Utf8(m_fltVoltCtrl->GetValue());
            if (!vt.empty() && m_fltVoltModeIdx == 0)
            {
                setFilterVoltModeIndex(1); // auto-activate Exact "=" when user types a voltage
            }
            scheduleFilterDebounce(false, false);
        });
        m_fltVoltCtrl->Bind(wxEVT_TEXT_ENTER, [scheduleFilterDebounce](wxCommandEvent&) {
            scheduleFilterDebounce(false, true);
        });
        fltRow->Add(m_fltVoltCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        addFltLabel("介质:");
        m_fltSpecCtrl = new wxTextCtrl(m_candCard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
        m_fltSpecCtrl->SetMinSize(FromDIP(wxSize(56, 24)));
        m_fltSpecCtrl->SetHint(wxString::FromUTF8("X5R/C0G"));
        m_fltSpecCtrl->Bind(wxEVT_TEXT, [scheduleFilterDebounce](wxCommandEvent&) { scheduleFilterDebounce(false, false); });
        m_fltSpecCtrl->Bind(wxEVT_TEXT_ENTER, [scheduleFilterDebounce](wxCommandEvent&) { scheduleFilterDebounce(false, true); });
        fltRow->Add(m_fltSpecCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_candSearchCtrl = new wxTextCtrl(m_candCard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
        m_candSearchCtrl->SetMinSize(FromDIP(wxSize(100, 24)));
        m_candSearchCtrl->SetHint(wxString::FromUTF8("关键词/LCSC/MPN..."));
        m_candSearchCtrl->Bind(wxEVT_TEXT, [scheduleFilterDebounce](wxCommandEvent&) { scheduleFilterDebounce(false, false); });
        m_candSearchCtrl->Bind(wxEVT_TEXT_ENTER, [scheduleFilterDebounce](wxCommandEvent&) { scheduleFilterDebounce(false, true); });
        fltRow->Add(m_candSearchCtrl, 1, wxALIGN_CENTER_VERTICAL);

        cs->Add(fltRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        m_candList = new QuickSwapCandidateListBox(
            m_candCard, &m_candidates,
            [this](size_t r) { applyCandidateRow(r, false); },
            [this](size_t r) { applyCandidateRow(r, true); },
            m_dark);
        cs->Add(m_candList, 1, wxEXPAND | wxALL, FromDIP(8));
        m_candCard->SetSizer(cs);
    }
    root->Add(m_candCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 5. Footer
    {
        auto* ftr = new wxBoxSizer(wxHORIZONTAL);

        m_writebackBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("同步回写本地物料库"),
                                              MacIconId::Save, MacButtonVariant::Capsule);
        m_writebackBtn->SetMinHeightDip(28);
        m_writebackBtn->SetActive(m_writeback);
        m_writebackBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_writeback = !m_writeback;
            m_writebackBtn->SetActive(m_writeback);
            m_writebackBtn->SetVariant(m_writeback ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        });
        ftr->Add(m_writebackBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_fullPropsBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("完整属性表 (E)..."),
                                              MacIconId::Properties, MacButtonVariant::Ghost);
        m_fullPropsBtn->SetMinHeightDip(28);
        m_fullPropsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            ApplyCurrentEditsToPayload();
            m_openFullProperties = true;
            m_payload.open_full_properties = true;
            EndModal(wxID_OK);
        });
        if (!m_batchTitleOverride.empty()) m_fullPropsBtn->Hide();
        ftr->Add(m_fullPropsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_statusLbl = new wxStaticText(this, wxID_ANY, wxEmptyString);
        ftr->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_cancelBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("取消"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_cancelBtn->SetMinHeightDip(30);
        m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        ftr->Add(m_cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_applyBtn = new MacToolbarButton(this, wxID_ANY,
                                          wxString::FromUTF8(m_batchTitleOverride.empty()
                                                                 ? "应用替换（不断线）"
                                                                 : "批量应用替换（不断线）"),
                                          MacIconId::SyncEco, MacButtonVariant::PrimaryAccent);
        m_applyBtn->SetMinHeightDip(30);
        m_applyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            ApplyCurrentEditsToPayload();
            EndModal(wxID_OK);
        });
        ftr->Add(m_applyBtn, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(ftr, 0, wxEXPAND | wxALL, FromDIP(14));
    }

    if (m_valCtrl)
    {
        m_valCtrl->Bind(wxEVT_TEXT, [scheduleFilterDebounce](wxCommandEvent&) {
            scheduleFilterDebounce(true, false);
        });
        m_valCtrl->Bind(wxEVT_TEXT_ENTER, [scheduleFilterDebounce](wxCommandEvent&) {
            scheduleFilterDebounce(true, true);
        });
    }
    if (m_fpCtrl)
    {
        m_fpCtrl->Bind(wxEVT_TEXT, [scheduleFilterDebounce](wxCommandEvent&) {
            scheduleFilterDebounce(true, false);
        });
        m_fpCtrl->Bind(wxEVT_TEXT_ENTER, [scheduleFilterDebounce](wxCommandEvent&) {
            scheduleFilterDebounce(true, true);
        });
    }

    SetSizer(root);
    SetMinSize(FromDIP(wxSize(760, 580)));
    SetSize(FromDIP(wxSize(860, 640)));
    syncFiltersFromCurrentFields(true);
    refreshCandidates();
    applyTheme(m_dark);
    LixteenApplyAppWindowIcon(this);
    LixteenApplyWindowChromeTheme(this);
    CentreOnParent();
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::syncFiltersFromCurrentFields(bool aAllowOverrideUserFilters)
{
    if (!aAllowOverrideUserFilters) return;
    m_syncingFilters = true;

    const std::string curVal   = m_valCtrl ? Utf8(m_valCtrl->GetValue()) : m_payload.value;
    const std::string curFp    = m_fpCtrl ? Utf8(m_fpCtrl->GetValue()) : m_payload.footprint;
    const std::string curSpecs = m_specsCtrl ? Utf8(m_specsCtrl->GetValue()) : m_payload.specs;
    const auto parsedValOnly   = library::ParseComponentValueAndSpecs(
        m_payload.ref.empty() ? m_payload.lib_id : m_payload.ref, curVal, curFp, "");
    const auto parsedFull      = library::ParseComponentValueAndSpecs(
        m_payload.ref.empty() ? m_payload.lib_id : m_payload.ref, curVal, curFp, curSpecs);

    // 1. Category
    {
        int catIdx = 0;
        const auto& cats = QuickSwapCategories();
        for (size_t i = 0; i < cats.size(); ++i)
        {
            if (parsedFull.category == cats[i].code)
            {
                catIdx = static_cast<int>(i);
                break;
            }
        }
        setFilterCategoryIndex(catIdx);
    }

    // 2. Primary Value (e.g. "22uF" from "22uF 25V")
    if (m_fltValCtrl)
    {
        m_fltValCtrl->ChangeValue(Wx(parsedValOnly.primary_value));
    }

    // 3. Package Code (e.g. "0805" from "LX_FP_Chip:C_0805")
    if (m_fltPkgCtrl)
    {
        m_fltPkgCtrl->ChangeValue(Wx(parsedFull.package_code));
    }

    // Highlight matching Quick Package Pill button
    const std::string pkgLow = ToLowerAscii(parsedFull.package_code);
    for (auto* b : m_pkgPillBtns)
    {
        if (!b) continue;
        const bool sel = !pkgLow.empty() && ToLowerAscii(Utf8(b->GetLabel())) == pkgLow;
        b->SetActive(sel);
        b->SetVariant(sel ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
    }

    // 4. Voltage Rating: prioritize explicit voltage in Value (e.g. "22uF 25V" -> exact "= 25V")
    if (m_fltVoltCtrl)
    {
        if (parsedValOnly.voltage_v > 0.0)
        {
            setFilterVoltModeIndex(1); // Exact "="
            m_fltVoltCtrl->ChangeValue(Wx(FormatVoltageNumber(parsedValOnly.voltage_v)));
        }
        else if (parsedFull.voltage_v > 0.0 && parsedFull.category == "capacitor")
        {
            setFilterVoltModeIndex(1); // Exact "=" from capacitor specs
            m_fltVoltCtrl->ChangeValue(Wx(FormatVoltageNumber(parsedFull.voltage_v)));
        }
        else
        {
            setFilterVoltModeIndex(0); // Any
            m_fltVoltCtrl->ChangeValue(wxEmptyString);
        }
    }

    // 5. Dielectric / Spec tag (only if explicitly written in Value, so filter isn't overly rigid)
    if (m_fltSpecCtrl)
    {
        m_fltSpecCtrl->ChangeValue(Wx(parsedValOnly.dielectric));
    }

    m_syncingFilters = false;
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::setFilterCategoryIndex(int aIdx)
{
    const auto& cats = QuickSwapCategories();
    m_fltCatIdx = (aIdx >= 0 && static_cast<size_t>(aIdx) < cats.size()) ? aIdx : 0;
    if (m_fltCatBtn)
    {
        m_fltCatBtn->SetLabel(wxString::FromUTF8(cats[static_cast<size_t>(m_fltCatIdx)].label));
        m_fltCatBtn->SetActive(m_fltCatIdx > 0);
        m_fltCatBtn->SetVariant(m_fltCatIdx > 0 ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        if (m_candCard) m_candCard->Layout();
    }
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::setFilterVoltModeIndex(int aIdx)
{
    static const char* kShortLabels[] = {"不限", "=", "≥"};
    m_fltVoltModeIdx = (aIdx >= 0 && aIdx < 3) ? aIdx : 0;
    if (m_fltVoltModeBtn)
    {
        m_fltVoltModeBtn->SetLabel(wxString::FromUTF8(kShortLabels[m_fltVoltModeIdx]));
        m_fltVoltModeBtn->SetActive(m_fltVoltModeIdx > 0);
        m_fltVoltModeBtn->SetVariant(m_fltVoltModeIdx > 0 ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        if (m_candCard) m_candCard->Layout();
    }
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::buildQuickPackagePills()
{
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    auto* lbl = new wxStaticText(m_pkgCard, wxID_ANY, wxString::FromUTF8("一键常用封装:"));
    wxFont bf = lbl->GetFont();
    bf.SetWeight(wxFONTWEIGHT_BOLD);
    lbl->SetFont(bf);
    row->Add(lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    std::vector<std::string> pills;
    if (m_payload.pin_count <= 2)
    {
        pills = {"0201", "0402", "0603", "0805", "1206", "SOD-123"};
    }
    else if (m_payload.pin_count == 3)
    {
        pills = {"SOT-23", "SOT-223", "SOT-89", "TO-252"};
    }
    else if (m_payload.pin_count <= 8)
    {
        pills = {"SOIC-8", "TSSOP-8", "SOT-23-5", "SOT-23-6", "QFN-8"};
    }
    else if (m_payload.pin_count <= 24)
    {
        pills = {"SOIC-16", "TSSOP-16", "QFN-16", "QFN-24", "USB-C"};
    }
    else
    {
        pills = {"QFN-32", "LQFP-32", "LQFP-48", "LQFP-64", "BGA-64"};
    }

    for (const auto& code : pills)
    {
        auto* btn = new MacToolbarButton(m_pkgCard, wxID_ANY, Wx(code),
                                         MacIconId::None, MacButtonVariant::Capsule);
        btn->SetMinHeightDip(26);
        btn->Bind(wxEVT_BUTTON, [this, code](wxCommandEvent&) { applyQuickPackageCode(code); });
        row->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        m_pkgPillBtns.push_back(btn);
    }

    row->AddStretchSpacer(1);
    m_pickFpBtn = new MacToolbarButton(m_pkgCard, wxID_ANY, wxString::FromUTF8("封装库选型..."),
                                       MacIconId::PcbBoard, MacButtonVariant::TintedAccent);
    m_pickFpBtn->SetMinHeightDip(26);
    m_pickFpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (!m_host) return;
        std::string chosen;
        bool        fallback = false;
        const std::string curFp  = m_fpCtrl ? Utf8(m_fpCtrl->GetValue()) : m_payload.footprint;
        const std::string curVal = m_valCtrl ? Utf8(m_valCtrl->GetValue()) : m_payload.value;
        const std::string ctxPayload = "@LIXTEEN_CTX:" + nlohmann::json({
            {"ref", m_payload.ref},
            {"lib_id", m_payload.lib_id},
            {"value", curVal},
            {"footprint", curFp},
            {"pin_count", m_payload.pin_count}
        }).dump();
        if (m_host->ShowFootprintPickerModal(this, curFp, ctxPayload, chosen, &fallback) &&
            !chosen.empty())
        {
            m_fpCtrl->SetValue(Wx(chosen));
        }
    });
    row->Add(m_pickFpBtn, 0, wxALIGN_CENTER_VERTICAL);

    auto* wrap = new wxBoxSizer(wxVERTICAL);
    wrap->Add(row, 0, wxEXPAND | wxALL, FromDIP(8));
    m_pkgCard->SetSizer(wrap);
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::applyQuickPackageCode(const std::string& aPkgCode)
{
    std::string resolvedFp = aPkgCode;
    if (m_host)
    {
        auto& db = m_host->GetPartsDatabase();
        const std::string refUp = ToLowerAscii(m_payload.ref);
        std::string prefix;
        if (m_payload.pin_count <= 2 && (aPkgCode == "0201" || aPkgCode == "0402" || aPkgCode == "0603" || aPkgCode == "0805" || aPkgCode == "1206"))
        {
            if (!refUp.empty() && refUp[0] == 'c') prefix = "C_";
            else if (!refUp.empty() && refUp[0] == 'l') prefix = "L_";
            else if (!refUp.empty() && refUp[0] == 'd') prefix = "LED_";
            else prefix = "R_";
        }
        const auto* rec = db.FindFootprint(prefix + aPkgCode);
        if (!rec) rec = db.FindFootprint(aPkgCode);
        if (rec) resolvedFp = rec->footprint_id;
    }
    if (m_fpCtrl)
    {
        m_fpCtrl->ChangeValue(Wx(resolvedFp));
        syncFiltersFromCurrentFields(true);
    }

    for (auto* b : m_pkgPillBtns)
    {
        const bool sel = (Utf8(b->GetLabel()) == aPkgCode);
        b->SetActive(sel);
        b->SetVariant(sel ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
    }
    refreshCandidates();
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::SetQuickPackagePill(const std::string& aCode)
{
    applyQuickPackageCode(aCode);
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::refreshCandidates()
{
    m_candidates.clear();
    if (!m_host)
    {
        if (m_candList) m_candList->RefreshRows();
        return;
    }

    auto& db = m_host->GetPartsDatabase();
    library::PartFilterQuery q;

    const auto& cats = QuickSwapCategories();
    if (m_fltCatIdx > 0 && static_cast<size_t>(m_fltCatIdx) < cats.size())
    {
        q.category = cats[static_cast<size_t>(m_fltCatIdx)].code;
    }
    if (m_fltValCtrl)  q.primary_value_filter = lixteen::util::TrimAscii(Utf8(m_fltValCtrl->GetValue()));
    if (m_fltPkgCtrl)  q.package_code         = lixteen::util::TrimAscii(Utf8(m_fltPkgCtrl->GetValue()));
    if (m_fltSpecCtrl) q.spec_tag             = lixteen::util::TrimAscii(Utf8(m_fltSpecCtrl->GetValue()));
    if (m_candSearchCtrl) q.search_query      = lixteen::util::TrimAscii(Utf8(m_candSearchCtrl->GetValue()));

    double voltV = 0.0;
    const int voltMode = m_fltVoltModeIdx;
    if (voltMode > 0 && m_fltVoltCtrl)
    {
        std::string vt = lixteen::util::TrimAscii(Utf8(m_fltVoltCtrl->GetValue()));
        while (!vt.empty() && (vt.back() == 'V' || vt.back() == 'v')) vt.pop_back();
        voltV = ParseDoubleOr(vt, 0.0);
        if (voltV > 0.0)
        {
            if (voltMode == 1) q.exact_voltage_v = voltV;
            else if (voltMode == 2) q.min_voltage_v = voltV;
        }
    }

    std::string summaryNote;
    m_candidates = db.QueryParts(q);

    // Smart progressive relaxation hints when exact voltage has zero stock in local DB
    if (m_candidates.empty() && q.exact_voltage_v > 0.0)
    {
        library::PartFilterQuery qGe = q;
        qGe.exact_voltage_v = 0.0;
        qGe.min_voltage_v   = voltV;
        auto geHits         = db.QueryParts(qGe);
        if (!geHits.empty())
        {
            m_candidates = std::move(geHits);
            summaryNote  = "精确 " + FormatVoltageNumber(voltV) + "V 暂无，已自动展示耐压 ≥ "
                          + FormatVoltageNumber(voltV) + "V 候选 (" + std::to_string(m_candidates.size()) + " 款)";
        }
        else
        {
            library::PartFilterQuery qAnyV = q;
            qAnyV.exact_voltage_v = 0.0;
            qAnyV.min_voltage_v   = 0.0;
            auto anyVHits         = db.QueryParts(qAnyV);
            if (!anyVHits.empty())
            {
                m_candidates = std::move(anyVHits);
                summaryNote  = "同值同封装暂无 " + FormatVoltageNumber(voltV) + "V，已展示其他耐压版本 ("
                              + std::to_string(m_candidates.size()) + " 款)";
            }
        }
    }

    if (m_candidates.empty() && !q.primary_value_filter.empty() && !q.package_code.empty())
    {
        // Try same package + category without strict primary value so user sees available parts in same footprint
        library::PartFilterQuery qPkg = q;
        qPkg.primary_value_filter.clear();
        auto pkgHits = db.QueryParts(qPkg);
        if (!pkgHits.empty())
        {
            m_candidates = std::move(pkgHits);
            summaryNote  = "未找到精确值「" + q.primary_value_filter + "」，已展示同封装 "
                          + q.package_code + " 候选 (" + std::to_string(m_candidates.size()) + " 款)";
        }
    }

    if (m_candidates.size() > 60) m_candidates.resize(60);

    if (m_fltSummaryLbl)
    {
        if (!summaryNote.empty())
        {
            m_fltSummaryLbl->SetLabel(Wx(summaryNote));
        }
        else
        {
            std::string desc = "匹配 " + std::to_string(m_candidates.size()) + " 款";
            std::vector<std::string> tags;
            if (!q.primary_value_filter.empty()) tags.push_back(q.primary_value_filter);
            if (!q.package_code.empty()) tags.push_back(q.package_code);
            if (q.exact_voltage_v > 0.0) tags.push_back("耐压=" + FormatVoltageNumber(q.exact_voltage_v) + "V");
            else if (q.min_voltage_v > 0.0) tags.push_back("耐压≥" + FormatVoltageNumber(q.min_voltage_v) + "V");
            if (!q.spec_tag.empty()) tags.push_back(q.spec_tag);
            if (!tags.empty())
            {
                desc += "（";
                for (size_t i = 0; i < tags.size(); ++i)
                {
                    if (i > 0) desc += " · ";
                    desc += tags[i];
                }
                desc += "）";
            }
            m_fltSummaryLbl->SetLabel(Wx(desc));
        }
    }

    if (m_candList) m_candList->RefreshRows();
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::applyCandidateRow(size_t aRow, bool aConfirmAndClose)
{
    if (aRow >= m_candidates.size()) return;
    const auto& r = m_candidates[aRow];

    m_syncingFilters = true;
    if (m_valCtrl && !r.value.empty())
    {
        // Preserve user's compound "Value Voltage" notation style (e.g. "22uF 25V") when user typed voltage in Value!
        const auto curParsed = library::ParseComponentValueAndSpecs(
            m_payload.ref, Utf8(m_valCtrl->GetValue()), "", "");
        if (curParsed.voltage_from_value && r.voltage_rating_v > 0.0)
        {
            const std::string curRaw = Utf8(m_valCtrl->GetValue());
            const char sep = (curRaw.find('/') != std::string::npos) ? '/' : ' ';
            m_valCtrl->ChangeValue(Wx(r.value + sep + FormatVoltageNumber(r.voltage_rating_v) + "V"));
        }
        else
        {
            m_valCtrl->ChangeValue(Wx(r.value));
        }
    }
    if (m_fpCtrl && !r.footprint_id.empty()) m_fpCtrl->ChangeValue(Wx(r.footprint_id));
    if (m_lcscCtrl) m_lcscCtrl->ChangeValue(Wx(r.lcsc_part));
    if (m_mpnCtrl) m_mpnCtrl->ChangeValue(Wx(r.mpn));
    if (m_mfrCtrl) m_mfrCtrl->ChangeValue(Wx(r.manufacturer));
    if (m_specsCtrl) m_specsCtrl->ChangeValue(Wx(r.specs));
    m_payload.datasheet_url = r.datasheet_url;
    m_payload.package_code  = r.package_code;
    m_payload.part_id       = r.part_id;
    m_syncingFilters        = false;

    if (m_statusLbl)
    {
        std::string st = "✓ 已套用候选物料: " + r.lcsc_part + " (" + r.footprint_id;
        if (r.voltage_rating_v > 0.0) st += " · " + FormatVoltageNumber(r.voltage_rating_v) + "V";
        st += ")";
        m_statusLbl->SetLabel(Wx(st));
    }

    if (aConfirmAndClose)
    {
        ApplyCurrentEditsToPayload();
        EndModal(wxID_OK);
    }
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::ApplyCurrentEditsToPayload()
{
    if (m_valCtrl) m_payload.value = Utf8(m_valCtrl->GetValue());
    if (m_fpCtrl) m_payload.footprint = Utf8(m_fpCtrl->GetValue());
    if (m_lcscCtrl) m_payload.lcsc_part = Utf8(m_lcscCtrl->GetValue());
    if (m_mpnCtrl) m_payload.mpn = Utf8(m_mpnCtrl->GetValue());
    if (m_mfrCtrl) m_payload.manufacturer = Utf8(m_mfrCtrl->GetValue());
    if (m_specsCtrl) m_payload.specs = Utf8(m_specsCtrl->GetValue());
    if (m_payload.package_code.empty() && !m_payload.footprint.empty())
    {
        m_payload.package_code = library::NormalizePackageToken(
            library::StripFootprintDensitySuffix(m_payload.footprint));
    }
    m_payload.writeback_to_local_db = m_writeback;
    m_payload.open_full_properties  = m_openFullProperties;
}

void LIXTEEN_QUICK_PART_SWAP_DIALOG::applyTheme(bool aDark)
{
    m_dark = aDark;
    const auto pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetForegroundColour(pal.textPrimary);
    StyleStaticTextsRecursive(this, pal);
    if (m_subLbl) m_subLbl->SetForegroundColour(pal.textSecondary);
    if (m_fltSummaryLbl) m_fltSummaryLbl->SetForegroundColour(pal.accent);
    if (m_statusLbl) m_statusLbl->SetForegroundColour(pal.accentGreen);
    for (auto* card : {m_pkgCard, m_fieldsCard, m_candCard})
        if (card) card->SetCardColours(pal.cardBg, pal.hairline);
    for (auto* tc : {m_valCtrl, m_fpCtrl, m_lcscCtrl, m_mpnCtrl, m_mfrCtrl, m_specsCtrl,
                     m_fltValCtrl, m_fltPkgCtrl, m_fltVoltCtrl, m_fltSpecCtrl, m_candSearchCtrl})
    {
        if (tc) StyleInputCtrl(tc, pal);
    }
    for (auto* b : {m_fltCatBtn, m_fltVoltModeBtn, m_pickFpBtn, m_resetFltBtn, m_relaxFltBtn, m_writebackBtn, m_fullPropsBtn, m_cancelBtn, m_applyBtn})
        if (b) b->ApplyTheme(aDark);
    if (m_candCard)
    {
        for (auto* b : {m_fltCatBtn, m_fltVoltModeBtn, m_resetFltBtn, m_relaxFltBtn})
            if (b) b->SetBackgroundColour(pal.cardBg);
    }
    if (m_fieldsCard)
    {
        for (wxWindow* child : m_fieldsCard->GetChildren())
        {
            if (auto* btn = dynamic_cast<MacToolbarButton*>(child))
            {
                btn->SetBackgroundColour(pal.cardBg);
                btn->ApplyTheme(aDark);
            }
        }
    }
    Refresh(true);
}

// ============================================================================
// LIXTEEN_PIN_STUB_DIALOG
// ============================================================================
LIXTEEN_PIN_STUB_DIALOG::LIXTEEN_PIN_STUB_DIALOG(
    wxWindow*                 aParent,
    LIXTEEN_WORKBENCH_HOST*   aHost,
    LixteenPinStubWizardSpec& aSpec)
    : wxDialog(aParent, wxID_ANY,
               wxString::FromUTF8("自定义连续引线与增量网络标号 (D0..D7 / PA0..PA15)"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_spec(aSpec)
    , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    m_titleLbl = new wxStaticText(this, wxID_ANY, Wx("连续引线与增量标号 · " + m_spec.ref));
    LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    root->Add(m_titleLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    m_subLbl = new wxStaticText(
        this, wxID_ANY,
        Wx("自动识别引脚朝外方向，在 50 mil 电气格点一键引出导线与悬浮标号（单步 Ctrl+Z 可撤销）"));
    root->Add(m_subLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    m_mainCard = new MacCardPanel(this, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);

        auto* pRow = new wxBoxSizer(wxHORIZONTAL);
        pRow->Add(new wxStaticText(m_mainCard, wxID_ANY, wxString::FromUTF8("命名模板:")),
                  0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_patternCtrl = new wxTextCtrl(m_mainCard, wxID_ANY, Wx(m_spec.label_pattern));
        m_patternCtrl->SetMinSize(FromDIP(wxSize(220, 26)));
        m_patternCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { updatePatternPreview(); });
        pRow->Add(m_patternCtrl, 1, wxALIGN_CENTER_VERTICAL);
        cs->Add(pRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* preRow = new wxBoxSizer(wxHORIZONTAL);
        const char* presets[] = {"AUTO", "D0..D7", "PA0..PA15", "CH1", "SPI1_*"};
        for (const char* p : presets)
        {
            auto* b = new MacToolbarButton(m_mainCard, wxID_ANY, wxString::FromUTF8(p),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinHeightDip(24);
            std::string pStr(p);
            b->Bind(wxEVT_BUTTON, [this, pStr](wxCommandEvent&) {
                if (m_patternCtrl) m_patternCtrl->SetValue(Wx(pStr));
                updatePatternPreview();
            });
            preRow->Add(b, 0, wxRIGHT, FromDIP(5));
            m_presetBtns.push_back(b);
        }
        cs->Add(preRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        m_previewLbl = new wxStaticText(m_mainCard, wxID_ANY, wxEmptyString);
        cs->Add(m_previewLbl, 0, wxBOTTOM, FromDIP(10));

        cs->Add(new wxStaticText(m_mainCard, wxID_ANY, wxString::FromUTF8("引出引脚方位:")),
                0, wxBOTTOM, FromDIP(4));
        m_sideSeg = new MacSegmentedControl(
            m_mainCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("全部外扩"), {}},
                {MacIconId::None, wxString::FromUTF8("光标侧"), {}},
                {MacIconId::None, wxString::FromUTF8("仅左侧"), {}},
                {MacIconId::None, wxString::FromUTF8("仅右侧"), {}},
                {MacIconId::None, wxString::FromUTF8("仅顶侧"), {}},
                {MacIconId::None, wxString::FromUTF8("仅底侧"), {}},
            });
        m_sideSeg->SetSegmentMetricsDip(68, 26);
        m_sideSeg->SetSelectedIndex(std::clamp(m_spec.side_filter, 0, 5));
        cs->Add(m_sideSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

        auto* optRow = new wxBoxSizer(wxHORIZONTAL);
        m_lenSeg = new MacSegmentedControl(
            m_mainCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("100 mil"), {}},
                {MacIconId::None, wxString::FromUTF8("200 mil"), {}},
                {MacIconId::None, wxString::FromUTF8("300 mil"), {}},
            });
        m_lenSeg->SetSegmentMetricsDip(66, 26);
        m_lenSeg->SetSelectedIndex(m_spec.stub_length_mm <= 3.0 ? 0 : (m_spec.stub_length_mm >= 7.0 ? 2 : 1));
        optRow->Add(m_lenSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_skipPwrBtn = new MacToolbarButton(m_mainCard, wxID_ANY, wxString::FromUTF8("跳过电源/NC"),
                                            MacIconId::None,
                                            m_spec.skip_power_and_nc ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        m_skipPwrBtn->SetMinHeightDip(26);
        m_skipPwrBtn->SetActive(m_spec.skip_power_and_nc);
        m_skipPwrBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_spec.skip_power_and_nc = !m_spec.skip_power_and_nc;
            m_skipPwrBtn->SetActive(m_spec.skip_power_and_nc);
            m_skipPwrBtn->SetVariant(m_spec.skip_power_and_nc ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        });
        optRow->Add(m_skipPwrBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_busSpineBtn = new MacToolbarButton(m_mainCard, wxID_ANY, wxString::FromUTF8("绘制汇总总线"),
                                             MacIconId::DrawBus,
                                             m_spec.draw_bus_spine ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        m_busSpineBtn->SetMinHeightDip(26);
        m_busSpineBtn->SetActive(m_spec.draw_bus_spine);
        m_busSpineBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_spec.draw_bus_spine = !m_spec.draw_bus_spine;
            m_busSpineBtn->SetActive(m_spec.draw_bus_spine);
            m_busSpineBtn->SetVariant(m_spec.draw_bus_spine ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        });
        optRow->Add(m_busSpineBtn, 0, wxALIGN_CENTER_VERTICAL);
        cs->Add(optRow, 0, wxEXPAND);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(cs, 1, wxEXPAND | wxALL, FromDIP(12));
        m_mainCard->SetSizer(wrap);
    }
    root->Add(m_mainCard, 1, wxEXPAND | wxALL, FromDIP(12));

    auto* ftr = new wxBoxSizer(wxHORIZONTAL);
    ftr->AddStretchSpacer(1);
    m_cancelBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("取消"),
                                       MacIconId::None, MacButtonVariant::Capsule);
    m_cancelBtn->SetMinHeightDip(30);
    m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    ftr->Add(m_cancelBtn, 0, wxRIGHT, FromDIP(8));

    m_applyBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("一键生成引线与标号"),
                                      MacIconId::DrawWire, MacButtonVariant::PrimaryAccent);
    m_applyBtn->SetMinHeightDip(30);
    m_applyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        ApplyControlsToSpec();
        EndModal(wxID_OK);
    });
    ftr->Add(m_applyBtn, 0);
    root->Add(ftr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(14));

    SetSizer(root);
    SetSize(FromDIP(wxSize(560, 340)));
    updatePatternPreview();
    applyTheme(m_dark);
    LixteenApplyAppWindowIcon(this);
    LixteenApplyWindowChromeTheme(this);
    CentreOnParent();
}

void LIXTEEN_PIN_STUB_DIALOG::ApplyControlsToSpec()
{
    if (m_patternCtrl) m_spec.label_pattern = Utf8(m_patternCtrl->GetValue());
    if (m_sideSeg) m_spec.side_filter = m_sideSeg->GetSelectedIndex();
    if (m_lenSeg)
    {
        const int idx = m_lenSeg->GetSelectedIndex();
        m_spec.stub_length_mm = (idx == 0) ? 2.54 : (idx == 2 ? 7.62 : 5.08);
    }
}

void LIXTEEN_PIN_STUB_DIALOG::updatePatternPreview()
{
    if (!m_previewLbl || !m_patternCtrl) return;
    const auto seq = cad::ExpandSequentialLabelPattern(
        Utf8(m_patternCtrl->GetValue()), {"PA0", "PA1", "PA2", "PA3", "PA4"}, 5);
    std::string preview = "预览序列: ";
    for (size_t i = 0; i < seq.size(); ++i)
    {
        if (i > 0) preview += ", ";
        preview += seq[i];
    }
    preview += " ...";
    m_previewLbl->SetLabel(Wx(preview));
}

void LIXTEEN_PIN_STUB_DIALOG::applyTheme(bool aDark)
{
    m_dark = aDark;
    const auto pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetForegroundColour(pal.textPrimary);
    StyleStaticTextsRecursive(this, pal);
    if (m_subLbl) m_subLbl->SetForegroundColour(pal.textSecondary);
    if (m_previewLbl) m_previewLbl->SetForegroundColour(pal.accent);
    if (m_mainCard) m_mainCard->SetCardColours(pal.cardBg, pal.hairline);
    if (m_sideSeg) m_sideSeg->ApplyTheme(aDark);
    if (m_lenSeg) m_lenSeg->ApplyTheme(aDark);
    for (auto* b : m_presetBtns) if (b) b->ApplyTheme(aDark);
    for (auto* b : {m_skipPwrBtn, m_busSpineBtn, m_cancelBtn, m_applyBtn})
        if (b) b->ApplyTheme(aDark);
    Refresh(true);
}

// ============================================================================
// DxfOutlinePreviewCanvas (High-DPI Non-Orthogonal Contour + Origin Crosshair)
// ============================================================================
class DxfOutlinePreviewCanvas : public wxPanel
{
public:
    DxfOutlinePreviewCanvas(wxWindow* aParent, bool aDark)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_dark(aDark)
    {
        SetMinSize(FromDIP(wxSize(420, 340)));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &DxfOutlinePreviewCanvas::onPaint, this);
    }

    void SetData(const std::vector<cad::OutlinePrimitive2D>& aPrims,
                 const cad::BoardOutlineChainAndOriginResult& aAnalysis)
    {
        m_prims    = aPrims;
        m_analysis = aAnalysis;
        Refresh(false);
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
        const wxSize sz = GetClientSize();
        if (sz.x < 10 || sz.y < 10) return;

        const wxColour bg      = m_dark ? wxColour(16, 20, 26) : wxColour(248, 250, 253);
        const wxColour gridCol = m_dark ? wxColour(32, 39, 50) : wxColour(226, 232, 240);
        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.x, sz.y);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const double W = sz.x;
        const double H = sz.y;

        if (m_prims.empty() || !m_analysis.ok)
        {
            const wxFont f = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);
            gc->SetFont(f, m_dark ? wxColour(150, 162, 182) : wxColour(96, 108, 128));
            gc->DrawText(wxString::FromUTF8("请选择非正交 DXF 文件，或点击「加载当前板框」预览"), FromDIP(20), H * 0.48);
            return;
        }

        const double spanW = std::max(5.0, m_analysis.width_mm);
        const double spanH = std::max(5.0, m_analysis.height_mm);
        const double padPx = FromDIP(34);
        const double scale = std::min((W - 2.0 * padPx) / spanW, (H - 2.0 * padPx) / spanH);
        const double midX  = 0.5 * (m_analysis.min_x_mm + m_analysis.max_x_mm);
        const double midY  = 0.5 * (m_analysis.min_y_mm + m_analysis.max_y_mm);
        auto toSx = [&](double x) { return W * 0.5 + (x - midX) * scale; };
        auto toSy = [&](double y) { return H * 0.5 + (y - midY) * scale; };

        // Subtle millimeter grid
        const double stepMm = (scale >= 12.0) ? 5.0 : ((scale >= 5.0) ? 10.0 : 20.0);
        gc->SetPen(wxPen(gridCol, 1));
        for (double x = std::floor(m_analysis.min_x_mm / stepMm - 2) * stepMm; x <= m_analysis.max_x_mm + 2 * stepMm; x += stepMm)
        {
            const double sx = toSx(x);
            if (sx >= 0 && sx <= W) gc->StrokeLine(sx, 0, sx, H);
        }
        for (double y = std::floor(m_analysis.min_y_mm / stepMm - 2) * stepMm; y <= m_analysis.max_y_mm + 2 * stepMm; y += stepMm)
        {
            const double sy = toSy(y);
            if (sy >= 0 && sy <= H) gc->StrokeLine(0, sy, W, sy);
        }

        // Bounding box dashed guide
        gc->SetPen(wxPen(m_dark ? wxColour(80, 128, 196, 140) : wxColour(56, 108, 180, 130), 1, wxPENSTYLE_SHORT_DASH));
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->DrawRectangle(toSx(m_analysis.min_x_mm), toSy(m_analysis.min_y_mm),
                          m_analysis.width_mm * scale, m_analysis.height_mm * scale);

        // Edge.Cuts non-orthogonal primitives in signature KiCad yellow / amber
        const wxColour edgeCol = m_dark ? wxColour(250, 204, 62) : wxColour(198, 124, 0);
        const wxColour holeCol = m_dark ? wxColour(96, 210, 168) : wxColour(18, 142, 98);
        gc->SetBrush(*wxTRANSPARENT_BRUSH);

        for (const auto& p : m_prims)
        {
            if (p.kind == cad::OutlinePrimitiveKind::Circle)
            {
                gc->SetPen(wxPen(holeCol, 1.8));
                const double r = std::max(2.0, p.radius_mm * scale);
                gc->DrawEllipse(toSx(p.xm_mm) - r, toSy(p.ym_mm) - r, 2.0 * r, 2.0 * r);
                // Hole center cross
                gc->SetPen(wxPen(holeCol, 1.0));
                gc->StrokeLine(toSx(p.xm_mm) - 4, toSy(p.ym_mm), toSx(p.xm_mm) + 4, toSy(p.ym_mm));
                gc->StrokeLine(toSx(p.xm_mm), toSy(p.ym_mm) - 4, toSx(p.xm_mm), toSy(p.ym_mm) + 4);
            }
            else if (p.kind == cad::OutlinePrimitiveKind::Arc)
            {
                gc->SetPen(wxPen(edgeCol, 2.2));
                // Approximate 3-point arc smoothly through (p0, pm, p1) via quadratic/circumcircle sampling
                const double ax = p.x0_mm, ay = p.y0_mm;
                const double bx = p.xm_mm, by = p.ym_mm;
                const double cx = p.x1_mm, cy = p.y1_mm;
                const double d  = 2.0 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
                wxGraphicsPath path = gc->CreatePath();
                path.MoveToPoint(toSx(ax), toSy(ay));
                if (std::abs(d) > 1e-6)
                {
                    const double a2 = ax * ax + ay * ay;
                    const double b2 = bx * bx + by * by;
                    const double c2 = cx * cx + cy * cy;
                    const double ux = (a2 * (by - cy) + b2 * (cy - ay) + c2 * (ay - by)) / d;
                    const double uy = (a2 * (cx - bx) + b2 * (ax - cx) + c2 * (bx - ax)) / d;
                    const double r  = std::hypot(ax - ux, ay - uy);
                    auto norm = [](double ang)
                    {
                        constexpr double kTwoPi = 6.283185307179586;
                        while (ang < 0) ang += kTwoPi;
                        while (ang >= kTwoPi) ang -= kTwoPi;
                        return ang;
                    };
                    const double aS = norm(std::atan2(ay - uy, ax - ux));
                    const double aM = norm(std::atan2(by - uy, bx - ux));
                    const double aE = norm(std::atan2(cy - uy, cx - ux));
                    const double ccwE = norm(aE - aS);
                    const double ccwM = norm(aM - aS);
                    const double sweep = (ccwM <= ccwE) ? ccwE : (ccwE - 6.283185307179586);
                    constexpr int kSegs = 20;
                    for (int k = 1; k <= kSegs; ++k)
                    {
                        const double ang = aS + sweep * static_cast<double>(k) / kSegs;
                        path.AddLineToPoint(toSx(ux + r * std::cos(ang)), toSy(uy + r * std::sin(ang)));
                    }
                }
                else
                {
                    path.AddLineToPoint(toSx(bx), toSy(by));
                    path.AddLineToPoint(toSx(cx), toSy(cy));
                }
                gc->StrokePath(path);
            }
            else
            {
                gc->SetPen(wxPen(edgeCol, 2.2));
                gc->StrokeLine(toSx(p.x0_mm), toSy(p.y0_mm), toSx(p.x1_mm), toSy(p.y1_mm));
            }
        }

        // Precision Origin Crosshair Anchor (red bullseye + coordinate tag)
        const double ox = toSx(m_analysis.anchor_x_mm);
        const double oy = toSy(m_analysis.anchor_y_mm);
        const wxColour origCol = m_dark ? wxColour(255, 92, 92) : wxColour(216, 36, 36);
        gc->SetPen(wxPen(origCol, 1.8));
        gc->DrawEllipse(ox - 6.5, oy - 6.5, 13.0, 13.0);
        gc->StrokeLine(ox - 13.0, oy, ox + 13.0, oy);
        gc->StrokeLine(ox, oy - 13.0, ox, oy + 13.0);

        const wxFont tagFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);
        gc->SetFont(tagFont, origCol);
        gc->DrawText(Wx("原点 (" + FmtD(m_analysis.anchor_x_mm, 2) + ", " + FmtD(m_analysis.anchor_y_mm, 2) + " mm)"),
                     std::min(W - FromDIP(170), ox + 18.0), std::max(6.0, oy - 12.0));

        // Top overlay dimension readout
        gc->SetFont(tagFont, m_dark ? wxColour(176, 198, 228) : wxColour(42, 68, 112));
        gc->DrawText(Wx("外包尺寸 " + FmtD(m_analysis.width_mm, 2) + " × " + FmtD(m_analysis.height_mm, 2)
                        + " mm  |  图元 " + std::to_string(m_analysis.total_primitives)
                        + "  |  闭合环 " + std::to_string(m_analysis.closed_loop_count)),
                     FromDIP(12), FromDIP(8));
    }

    bool                                  m_dark = true;
    std::vector<cad::OutlinePrimitive2D>  m_prims;
    cad::BoardOutlineChainAndOriginResult m_analysis;
};

// ============================================================================
// LIXTEEN_DXF_OUTLINE_DIALOG
// ============================================================================
LIXTEEN_DXF_OUTLINE_DIALOG::LIXTEEN_DXF_OUTLINE_DIALOG(
    wxWindow*                    aParent,
    LIXTEEN_WORKBENCH_HOST*      aHost,
    LixteenDxfOutlineDialogSpec& aSpec)
    : wxDialog(aParent, wxID_ANY,
               wxString::FromUTF8("非正交 DXF 板框导入与原点精确定位"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_spec(aSpec)
    , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header
    {
        auto* hdr = new wxBoxSizer(wxHORIZONTAL);
        auto* col = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("非正交板框 DXF 导入与精确原点定位"));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
        col->Add(m_titleLbl, 0, wxBOTTOM, FromDIP(2));

        m_subLbl = new wxStaticText(
            this, wxID_ANY,
            wxString::FromUTF8("支持斜边、圆弧、带凸度多段线、样条与定位孔导入 Edge.Cuts，自动校验闭合轮廓并精确定位钻孔/网格原点"));
        col->Add(m_subLbl, 0);
        hdr->Add(col, 1, wxALIGN_CENTER_VERTICAL);

        m_loopBadge = new MacStatusBadge(this, wxString::FromUTF8("待加载轮廓"), MacBadgeTone::Accent, true);
        hdr->Add(m_loopBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));
        root->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
    }

    // 2. Main Split Body
    auto* body = new wxBoxSizer(wxHORIZONTAL);

    // Left Settings Column
    auto* leftCol = new wxBoxSizer(wxVERTICAL);

    // Card 1: DXF File & Parsing Options
    m_fileCard = new MacCardPanel(this, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);
        auto* s1 = new wxStaticText(m_fileCard, wxID_ANY, wxString::FromUTF8("1. 板框轮廓来源 (DXF / 当前板卡)"));
        wxFont sf = s1->GetFont();
        sf.SetWeight(wxFONTWEIGHT_BOLD);
        s1->SetFont(sf);
        cs->Add(s1, 0, wxBOTTOM, FromDIP(6));

        auto* pathRow = new wxBoxSizer(wxHORIZONTAL);
        m_pathCtrl = new wxTextCtrl(m_fileCard, wxID_ANY, Wx(m_spec.dxf_file_path));
        m_pathCtrl->SetHint(wxString::FromUTF8("留空则直接定位当前 PCB 现有 Edge.Cuts 板框..."));
        m_pathCtrl->SetMinSize(FromDIP(wxSize(220, 26)));
        pathRow->Add(m_pathCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_browseBtn = new MacToolbarButton(m_fileCard, wxID_ANY, wxString::FromUTF8("选择 DXF..."),
                                           MacIconId::OpenFolder, MacButtonVariant::TintedAccent);
        m_browseBtn->SetMinHeightDip(26);
        m_browseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            wxFileDialog fd(this, wxString::FromUTF8("选择非正交板框 DXF 文件"), "", "",
                            "DXF 文件 (*.dxf)|*.dxf|全部文件 (*.*)|*.*", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
            if (fd.ShowModal() == wxID_OK)
            {
                m_pathCtrl->SetValue(fd.GetPath());
                reloadOutlinePreview();
            }
        });
        pathRow->Add(m_browseBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_useBoardBtn = new MacToolbarButton(m_fileCard, wxID_ANY, wxString::FromUTF8("当前板框"),
                                             MacIconId::PcbBoard, MacButtonVariant::Capsule);
        m_useBoardBtn->SetMinHeightDip(26);
        m_useBoardBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_pathCtrl->Clear();
            reloadOutlinePreview();
        });
        pathRow->Add(m_useBoardBtn, 0, wxALIGN_CENTER_VERTICAL);
        cs->Add(pathRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        cs->Add(new wxStaticText(m_fileCard, wxID_ANY, wxString::FromUTF8("DXF 单位识别:")),
                0, wxBOTTOM, FromDIP(4));
        m_unitSeg = new MacSegmentedControl(
            m_fileCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("自动"), {}},
                {MacIconId::None, wxString::FromUTF8("mm"), {}},
                {MacIconId::None, wxString::FromUTF8("mil"), {}},
                {MacIconId::None, wxString::FromUTF8("inch"), {}},
            });
        m_unitSeg->SetSegmentMetricsDip(72, 26);
        m_unitSeg->SetSelectedIndex(std::clamp(m_spec.unit_mode, 0, 3));
        m_unitSeg->SetOnChanged([this](int) { reloadOutlinePreview(); });
        cs->Add(m_unitSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* pGrid = new wxFlexGridSizer(0, 4, FromDIP(6), FromDIP(8));
        pGrid->AddGrowableCol(1, 1);
        pGrid->AddGrowableCol(3, 1);
        pGrid->Add(new wxStaticText(m_fileCard, wxID_ANY, wxString::FromUTF8("闭合容差(mm)")), 0, wxALIGN_CENTER_VERTICAL);
        m_tolCtrl = new wxTextCtrl(m_fileCard, wxID_ANY, Wx(FmtD(m_spec.snap_tol_mm, 3)));
        m_tolCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { reloadOutlinePreview(); });
        pGrid->Add(m_tolCtrl, 1, wxEXPAND);

        pGrid->Add(new wxStaticText(m_fileCard, wxID_ANY, wxString::FromUTF8("板框线宽(mm)")), 0, wxALIGN_CENTER_VERTICAL);
        m_lineWCtrl = new wxTextCtrl(m_fileCard, wxID_ANY, Wx(FmtD(m_spec.line_width_mm, 2)));
        pGrid->Add(m_lineWCtrl, 1, wxEXPAND);
        cs->Add(pGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_replaceBtn = new MacToolbarButton(
            m_fileCard, wxID_ANY, wxString::FromUTF8("导入时自动替换旧 Edge.Cuts 板框"),
            MacIconId::None, m_spec.replace_existing ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        m_replaceBtn->SetMinHeightDip(26);
        m_replaceBtn->SetActive(m_spec.replace_existing);
        m_replaceBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_spec.replace_existing = !m_spec.replace_existing;
            m_replaceBtn->SetActive(m_spec.replace_existing);
            m_replaceBtn->SetVariant(m_spec.replace_existing ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        });
        cs->Add(m_replaceBtn, 0, wxEXPAND);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(cs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_fileCard->SetSizer(wrap);
    }
    leftCol->Add(m_fileCard, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Card 2: Precision Origin Alignment
    m_originCard = new MacCardPanel(this, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);
        auto* s2 = new wxStaticText(m_originCard, wxID_ANY, wxString::FromUTF8("2. 精确对齐原点基准"));
        wxFont sf = s2->GetFont();
        sf.SetWeight(wxFONTWEIGHT_BOLD);
        s2->SetFont(sf);
        cs->Add(s2, 0, wxBOTTOM, FromDIP(6));

        m_anchorSeg = new MacSegmentedControl(
            m_originCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("左下角"), {}},
                {MacIconId::None, wxString::FromUTF8("左上角"), {}},
                {MacIconId::None, wxString::FromUTF8("几何中心"), {}},
                {MacIconId::None, wxString::FromUTF8("首定位孔"), {}},
            });
        m_anchorSeg->SetSegmentMetricsDip(76, 26);
        m_anchorSeg->SetSelectedIndex(std::clamp(m_spec.origin_anchor, 0, 3));
        m_anchorSeg->SetOnChanged([this](int) { reloadOutlinePreview(); });
        cs->Add(m_anchorSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_actionModeSeg = new MacSegmentedControl(
            m_originCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("对齐钻孔与网格原点至基准"), {}},
                {MacIconId::None, wxString::FromUTF8("平移板框至目标坐标"), {}},
            });
        m_actionModeSeg->SetSegmentMetricsDip(158, 26);
        m_actionModeSeg->SetSelectedIndex(m_spec.translate_board ? 1 : 0);
        cs->Add(m_actionModeSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* cGrid = new wxFlexGridSizer(0, 4, FromDIP(6), FromDIP(8));
        cGrid->AddGrowableCol(1, 1);
        cGrid->AddGrowableCol(3, 1);
        cGrid->Add(new wxStaticText(m_originCard, wxID_ANY, wxString::FromUTF8("目标 X (mm)")), 0, wxALIGN_CENTER_VERTICAL);
        m_targetXCtrl = new wxTextCtrl(m_originCard, wxID_ANY, Wx(FmtD(m_spec.target_x_mm, 2)));
        cGrid->Add(m_targetXCtrl, 1, wxEXPAND);
        cGrid->Add(new wxStaticText(m_originCard, wxID_ANY, wxString::FromUTF8("目标 Y (mm)")), 0, wxALIGN_CENTER_VERTICAL);
        m_targetYCtrl = new wxTextCtrl(m_originCard, wxID_ANY, Wx(FmtD(m_spec.target_y_mm, 2)));
        cGrid->Add(m_targetYCtrl, 1, wxEXPAND);
        cs->Add(cGrid, 0, wxEXPAND);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(cs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_originCard->SetSizer(wrap);
    }
    leftCol->Add(m_originCard, 1, wxEXPAND);
    body->Add(leftCol, 0, wxEXPAND | wxRIGHT, FromDIP(10));

    // Right Preview & Diagnostics Column
    auto* rightCol = new wxBoxSizer(wxVERTICAL);

    m_previewCard = new MacCardPanel(this, 10);
    {
        auto* wrap = new wxBoxSizer(wxVERTICAL);
        m_previewCanvas = new DxfOutlinePreviewCanvas(m_previewCard, m_dark);
        wrap->Add(m_previewCanvas, 1, wxEXPAND | wxALL, FromDIP(6));
        m_previewCard->SetSizer(wrap);
    }
    rightCol->Add(m_previewCard, 1, wxEXPAND | wxBOTTOM, FromDIP(10));

    m_readoutCard = new MacCardPanel(this, 10);
    {
        auto* rs = new wxBoxSizer(wxVERTICAL);
        m_readoutTitle = new wxStaticText(m_readoutCard, wxID_ANY, wxString::FromUTF8("轮廓拓扑分析"));
        wxFont rf = m_readoutTitle->GetFont();
        rf.SetWeight(wxFONTWEIGHT_BOLD);
        m_readoutTitle->SetFont(rf);
        rs->Add(m_readoutTitle, 0, wxBOTTOM, FromDIP(4));
        m_readoutBody = new wxStaticText(m_readoutCard, wxID_ANY, wxEmptyString);
        rs->Add(m_readoutBody, 0, wxEXPAND);
        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(rs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_readoutCard->SetSizer(wrap);
    }
    rightCol->Add(m_readoutCard, 0, wxEXPAND);
    body->Add(rightCol, 1, wxEXPAND);
    root->Add(body, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    // 3. Footer
    {
        auto* ftr = new wxBoxSizer(wxHORIZONTAL);
        m_statusLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("应用后支持 Ctrl+Z 一键撤销全部板框与原点变更"));
        ftr->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_cancelBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("取消"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_cancelBtn->SetMinHeightDip(30);
        m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        ftr->Add(m_cancelBtn, 0, wxRIGHT, FromDIP(8));

        m_applyBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("执行板框导入与原点对齐"),
                                          MacIconId::SyncEco, MacButtonVariant::PrimaryAccent);
        m_applyBtn->SetMinHeightDip(30);
        m_applyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            ApplyControlsToSpec();
            EndModal(wxID_OK);
        });
        ftr->Add(m_applyBtn, 0);
        root->Add(ftr, 0, wxEXPAND | wxALL, FromDIP(14));
    }

    SetSizer(root);
    SetMinSize(FromDIP(wxSize(880, 580)));
    SetSize(FromDIP(wxSize(980, 640)));
    reloadOutlinePreview();
    applyTheme(m_dark);
    LixteenApplyAppWindowIcon(this);
    LixteenApplyWindowChromeTheme(this);
    CentreOnParent();
}

bool LIXTEEN_DXF_OUTLINE_DIALOG::LoadDxfPathForPreview(const std::string& aPathUtf8)
{
    if (m_pathCtrl) m_pathCtrl->SetValue(Wx(aPathUtf8));
    reloadOutlinePreview();
    return m_analysis.ok && !m_previewPrims.empty();
}

void LIXTEEN_DXF_OUTLINE_DIALOG::SetOriginAnchorMode(int aAnchorIdx)
{
    if (m_anchorSeg) m_anchorSeg->SetSelectedIndex(std::clamp(aAnchorIdx, 0, 3));
    reloadOutlinePreview();
}

void LIXTEEN_DXF_OUTLINE_DIALOG::ApplyControlsToSpec()
{
    if (m_pathCtrl) m_spec.dxf_file_path = Utf8(m_pathCtrl->GetValue());
    if (m_unitSeg) m_spec.unit_mode = m_unitSeg->GetSelectedIndex();
    m_spec.snap_tol_mm   = std::clamp(ParseDoubleOr(m_tolCtrl, 0.05), 0.002, 1.0);
    m_spec.line_width_mm = std::clamp(ParseDoubleOr(m_lineWCtrl, 0.15), 0.05, 1.0);
    if (m_anchorSeg) m_spec.origin_anchor = m_anchorSeg->GetSelectedIndex();
    if (m_actionModeSeg) m_spec.translate_board = (m_actionModeSeg->GetSelectedIndex() == 1);
    m_spec.target_x_mm = ParseDoubleOr(m_targetXCtrl, 0.0);
    m_spec.target_y_mm = ParseDoubleOr(m_targetYCtrl, 0.0);
}

void LIXTEEN_DXF_OUTLINE_DIALOG::reloadOutlinePreview()
{
    m_previewPrims.clear();
    const std::string dxfPath = m_pathCtrl ? Utf8(m_pathCtrl->GetValue()) : std::string();
    const int         uMode   = m_unitSeg ? m_unitSeg->GetSelectedIndex() : 0;

    if (!dxfPath.empty())
    {
        GRAPHICS_IMPORT_MGR mgr;
        if (auto plugin = mgr.GetPlugin(GRAPHICS_IMPORT_MGR::DXF))
        {
            if (auto* dxf = dynamic_cast<DXF_IMPORT_PLUGIN*>(plugin.get()))
            {
                switch (uMode)
                {
                case 1: dxf->SetUnit(DXF_IMPORT_UNITS::MM); break;
                case 2: dxf->SetUnit(DXF_IMPORT_UNITS::MILS); break;
                case 3: dxf->SetUnit(DXF_IMPORT_UNITS::INCH); break;
                default: dxf->SetUnit(DXF_IMPORT_UNITS::DEFAULT); break;
                }
            }
            DxfPreviewCollectorImporter collector;
            collector.SetPlugin(std::move(plugin));
            LOCALE_IO dummy;
            if (collector.Load(Wx(dxfPath)))
            {
                collector.Import(VECTOR2D(1.0, 1.0));
                m_previewPrims = std::move(collector.prims);
            }
        }
    }
    else
    {
        for (const auto& bp : m_spec.existing_board_outline)
        {
            cad::OutlinePrimitive2D p;
            p.kind      = static_cast<cad::OutlinePrimitiveKind>(bp.kind);
            p.x0_mm     = bp.x0_mm;
            p.y0_mm     = bp.y0_mm;
            p.xm_mm     = bp.xm_mm;
            p.ym_mm     = bp.ym_mm;
            p.x1_mm     = bp.x1_mm;
            p.y1_mm     = bp.y1_mm;
            p.radius_mm = bp.radius_mm;
            m_previewPrims.push_back(p);
        }
    }

    const auto anchor = static_cast<cad::OutlineOriginAnchor>(
        m_anchorSeg ? std::clamp(m_anchorSeg->GetSelectedIndex(), 0, 3) : 0);
    const double tol = std::clamp(ParseDoubleOr(m_tolCtrl, 0.05), 0.002, 1.0);
    const double tx  = ParseDoubleOr(m_targetXCtrl, 0.0);
    const double ty  = ParseDoubleOr(m_targetYCtrl, 0.0);
    m_analysis       = cad::ChainAndAlignBoardOutline(m_previewPrims, anchor, tx, ty, tol);

    if (m_previewCanvas) m_previewCanvas->SetData(m_previewPrims, m_analysis);
    updateReadout();
}

void LIXTEEN_DXF_OUTLINE_DIALOG::updateReadout()
{
    if (m_loopBadge)
    {
        if (m_analysis.has_closed_outer)
        {
            m_loopBadge->SetBadge(wxString::FromUTF8("✓ 闭合外框就绪"), MacBadgeTone::Success, true);
        }
        else if (m_analysis.ok)
        {
            m_loopBadge->SetBadge(wxString::FromUTF8("⚠ 存在开放线段"), MacBadgeTone::Warning, true);
        }
        else
        {
            m_loopBadge->SetBadge(wxString::FromUTF8("待加载轮廓"), MacBadgeTone::Accent, true);
        }
    }
    if (m_readoutTitle)
    {
        m_readoutTitle->SetLabel(Wx(m_analysis.ok ? m_analysis.summary : "未加载有效板框轮廓"));
    }
    if (m_readoutBody)
    {
        if (!m_analysis.ok)
        {
            m_readoutBody->SetLabel(wxString::FromUTF8("可选择外部 DXF 图纸，或直接对当前 PCB 现有 Edge.Cuts 执行原点对齐。"));
        }
        else
        {
            std::string body = "基准原点坐标: (" + FmtD(m_analysis.anchor_x_mm, 3) + ", "
                               + FmtD(m_analysis.anchor_y_mm, 3) + ") mm  |  非正交特征: "
                               + (m_analysis.has_non_orthogonal ? "含斜边/圆弧/圆孔" : "正交矩形");
            if (!m_analysis.diagnostics.empty())
            {
                body += "\n诊断提示: " + m_analysis.diagnostics.front();
            }
            m_readoutBody->SetLabel(Wx(body));
        }
    }
}

void LIXTEEN_DXF_OUTLINE_DIALOG::applyTheme(bool aDark)
{
    m_dark = aDark;
    const auto pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetForegroundColour(pal.textPrimary);
    StyleStaticTextsRecursive(this, pal);
    if (m_subLbl) m_subLbl->SetForegroundColour(pal.textSecondary);
    if (m_statusLbl) m_statusLbl->SetForegroundColour(pal.textSecondary);
    for (auto* c : {m_fileCard, m_originCard, m_previewCard, m_readoutCard})
        if (c) c->SetCardColours(pal.cardBg, pal.hairline);
    for (auto* s : {m_unitSeg, m_anchorSeg, m_actionModeSeg})
        if (s) s->ApplyTheme(aDark);
    for (auto* b : {m_browseBtn, m_useBoardBtn, m_replaceBtn, m_cancelBtn, m_applyBtn})
        if (b) b->ApplyTheme(aDark);
    if (m_loopBadge) m_loopBadge->ApplyTheme(aDark);
    if (m_previewCanvas) m_previewCanvas->ApplyTheme(aDark);
    Refresh(true);
}

// ============================================================================
// ProjectPartAuditListBox & LIXTEEN_PROJECT_PART_AUDIT_DIALOG
// ============================================================================
class ProjectPartAuditListBox : public wxVListBox
{
public:
    ProjectPartAuditListBox(wxWindow*                                                aParent,
                            std::vector<LIXTEEN_PROJECT_PART_AUDIT_DIALOG::DisplayRow>* aRows,
                            std::function<void(size_t)>                              aOnToggleCheck,
                            std::function<void(size_t)>                              aOnDClick,
                            bool                                                     aDark)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_rows(aRows)
        , m_onToggleCheck(std::move(aOnToggleCheck))
        , m_onDClick(std::move(aOnDClick))
        , m_dark(aDark)
    {
        SetMinSize(FromDIP(wxSize(760, 280)));
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt) {
            const int hit = VirtualHitTest(aEvt.GetPosition().y);
            if (hit >= 0 && aEvt.GetPosition().x <= FromDIP(36))
            {
                SetSelection(hit);
                if (m_onToggleCheck) m_onToggleCheck(static_cast<size_t>(hit));
                return;
            }
            aEvt.Skip();
        });
        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
            if (aEvt.GetKeyCode() == WXK_SPACE)
            {
                const int sel = GetSelection();
                if (sel >= 0 && m_onToggleCheck) m_onToggleCheck(static_cast<size_t>(sel));
                return;
            }
            aEvt.Skip();
        });
        Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) {
            const int sel = GetSelection();
            if (sel >= 0 && m_onDClick) m_onDClick(static_cast<size_t>(sel));
        });
    }

    void RefreshRows()
    {
        SetItemCount(m_rows ? m_rows->size() : 0);
        Refresh(false);
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        SetBackgroundColour(GetMacPalette(aDark).cardBg);
        Refresh(false);
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(60)); }

    void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const override
    {
        const auto pal = GetMacPalette(m_dark);
        wxColour bg = (n % 2 == 0) ? pal.cardBg
                                   : (m_dark ? wxColour(32, 36, 44) : wxColour(244, 247, 252));
        if (IsSelected(n)) bg = pal.accentSoftBg;
        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(rect);
    }

    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const override
    {
        if (!m_rows || n >= m_rows->size()) return;
        const auto& row = (*m_rows)[n];
        const auto  pal = GetMacPalette(m_dark);

        // 1. Rounded checkbox on far left
        const int cbSize = FromDIP(16);
        const int cbX    = rect.x + FromDIP(12);
        const int cbY    = rect.y + (rect.height - cbSize) / 2;
        dc.SetBrush(wxBrush(row.checked ? pal.accent : pal.inputBg));
        dc.SetPen(wxPen(row.checked ? pal.accent : pal.hairline, 1));
        dc.DrawRoundedRectangle(cbX, cbY, cbSize, cbSize, FromDIP(4));
        if (row.checked)
        {
            dc.SetPen(wxPen(wxColour(255, 255, 255), 2));
            dc.DrawLine(cbX + FromDIP(3), cbY + FromDIP(8), cbX + FromDIP(6), cbY + FromDIP(12));
            dc.DrawLine(cbX + FromDIP(6), cbY + FromDIP(12), cbX + FromDIP(13), cbY + FromDIP(4));
        }

        // 2. Right status badge
        wxColour badgeBg = pal.accentGreenSoftBg;
        wxColour badgeFg = pal.accentGreenSoftFg;
        if (row.issue_kind == LIXTEEN_PROJECT_PART_AUDIT_DIALOG::IssueKind::Conflict)
        {
            badgeBg = m_dark ? wxColour(92, 32, 36) : wxColour(254, 226, 226);
            badgeFg = m_dark ? wxColour(252, 165, 165) : wxColour(185, 28, 28);
        }
        else if (row.issue_kind == LIXTEEN_PROJECT_PART_AUDIT_DIALOG::IssueKind::Differs)
        {
            badgeBg = m_dark ? wxColour(92, 58, 22) : wxColour(254, 243, 199);
            badgeFg = m_dark ? wxColour(253, 224, 71) : wxColour(180, 83, 9);
        }
        else if (row.issue_kind == LIXTEEN_PROJECT_PART_AUDIT_DIALOG::IssueKind::Missing)
        {
            badgeBg = pal.accentBlueSoftBg;
            badgeFg = pal.accentBlueSoftFg;
        }

        const wxFont fSub = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        dc.SetFont(fSub);
        const wxString badgeStr = Wx(row.status_badge);
        const wxSize   bsz      = dc.GetTextExtent(badgeStr);
        const int      badgeW   = bsz.x + FromDIP(14);
        const int      bx       = rect.GetRight() - badgeW - FromDIP(10);
        const int      by       = rect.y + FromDIP(7);
        dc.SetBrush(wxBrush(badgeBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRoundedRectangle(bx, by, badgeW, bsz.y + FromDIP(6), FromDIP(6));
        dc.SetTextForeground(badgeFg);
        dc.DrawText(badgeStr, bx + FromDIP(7), by + FromDIP(3));

        // 3. Left text block (Line 1: Refs + Value + Footprint; Line 2: LCSC/MPN + Reason)
        const int x0 = rect.x + FromDIP(38);
        const int y1 = rect.y + FromDIP(6);
        const int maxTextW = std::max(FromDIP(120), bx - x0 - FromDIP(10));

        dc.SetClippingRegion(x0, rect.y, maxTextW, rect.height);
        wxFont fBold = GetFont();
        fBold.SetWeight(wxFONTWEIGHT_BOLD);
        dc.SetFont(fBold);
        dc.SetTextForeground(pal.textPrimary);
        int tw1 = 0, th1 = 0;
        dc.GetTextExtent(wxS("Ag"), &tw1, &th1);
        const int y2 = y1 + th1 + FromDIP(4);
        std::string line1 = row.refs_summary + "   |   " + (row.value.empty() ? "(空值)" : row.value)
                            + "   |   " + (row.footprint.empty() ? "(未设封装)" : row.footprint);
        dc.DrawText(Wx(line1), x0, y1);

        dc.SetFont(fSub);
        dc.SetTextForeground(
            row.issue_kind == LIXTEEN_PROJECT_PART_AUDIT_DIALOG::IssueKind::Conflict
                ? badgeFg
                : pal.textSecondary);
        std::string line2 = (row.lcsc_mpn.empty() ? "未绑定 LCSC/MPN" : row.lcsc_mpn);
        if (!row.reason_detail.empty()) line2 += "   ·   " + row.reason_detail;
        dc.DrawText(Wx(line2), x0, y2);
        dc.DestroyClippingRegion();
    }

private:
    std::vector<LIXTEEN_PROJECT_PART_AUDIT_DIALOG::DisplayRow>* m_rows = nullptr;
    std::function<void(size_t)>                                 m_onToggleCheck;
    std::function<void(size_t)>                                 m_onDClick;
    bool                                                        m_dark = true;
};

LIXTEEN_PROJECT_PART_AUDIT_DIALOG::LIXTEEN_PROJECT_PART_AUDIT_DIALOG(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    bool                    aOnlyInconsistentDefault)
    : wxDialog(aParent, wxID_ANY,
               wxString::FromUTF8("全工程器件快速替换与参数一致性管理"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    , m_filterTab(aOnlyInconsistentDefault ? 0 : 3)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header
    {
        auto* hdr = new wxBoxSizer(wxHORIZONTAL);
        auto* col = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(this, wxID_ANY,
                                      wxString::FromUTF8("全工程器件快速替换与参数一致性管理"));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
        col->Add(m_titleLbl, 0, wxBOTTOM, FromDIP(2));

        m_subLbl = new wxStaticText(
            this, wxID_ANY,
            wxString::FromUTF8("自动扫描全部原理图页，检出 Value / 耐压 / 介质 / 封装 / LCSC 料号不一致的器件，支持勾选批量智能筛选替换（不断线、可 Ctrl+Z 撤销）"));
        LixteenSetWindowFontRole(m_subLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        col->Add(m_subLbl, 0, wxTOP, FromDIP(3));
        hdr->Add(col, 1, wxALIGN_CENTER_VERTICAL);

        m_summaryBadge = new MacStatusBadge(this, wxString::FromUTF8("扫描中..."), MacBadgeTone::Accent, true);
        hdr->Add(m_summaryBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));
        root->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
    }

    // 2. Filter Toolbar Card
    m_toolbarCard = new MacCardPanel(this, 10);
    {
        auto* row = new wxBoxSizer(wxHORIZONTAL);

        m_filterSeg = new MacSegmentedControl(m_toolbarCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("全部不一致"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("耐压/参数冲突"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("缺封装/料号"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("全部器件"), wxEmptyString},
        });
        m_filterSeg->SetUseParentBg(true);
        m_filterSeg->SetSegmentMetricsDip(92, 26);
        m_filterSeg->SetSelectedIndex(m_filterTab);
        m_filterSeg->SetOnChanged([this](int aIdx) {
            m_filterTab = aIdx;
            rebuildVisibleRows();
        });
        row->Add(m_filterSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_groupToggleBtn = new MacToolbarButton(m_toolbarCard, wxID_ANY, wxString::FromUTF8("同值同封装合并"),
                                                MacIconId::FilterFunnel, MacButtonVariant::TintedAccent);
        m_groupToggleBtn->SetMinHeightDip(26);
        m_groupToggleBtn->SetStatusDot(true, m_groupByValPkg);
        m_groupToggleBtn->SetActive(m_groupByValPkg);
        m_groupToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_groupByValPkg = !m_groupByValPkg;
            m_groupToggleBtn->SetStatusDot(true, m_groupByValPkg);
            m_groupToggleBtn->SetActive(m_groupByValPkg);
            m_groupToggleBtn->SetVariant(m_groupByValPkg ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
            rebuildVisibleRows();
        });
        row->Add(m_groupToggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_searchCtrl = new wxTextCtrl(m_toolbarCard, wxID_ANY, wxEmptyString);
        m_searchCtrl->SetMinSize(FromDIP(wxSize(160, 26)));
        m_searchCtrl->SetHint(wxString::FromUTF8("搜索位号 / 值 / 25V / 封装 / LCSC..."));
        m_searchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { rebuildVisibleRows(); });
        row->Add(m_searchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_selectAllBtn = new MacToolbarButton(m_toolbarCard, wxID_ANY, wxString::FromUTF8("全选"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        m_selectAllBtn->SetMinHeightDip(26);
        m_selectAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            for (auto& r : m_visibleRows) r.checked = true;
            if (m_listBox) m_listBox->Refresh(false);
        });
        row->Add(m_selectAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_clearSelBtn = new MacToolbarButton(m_toolbarCard, wxID_ANY, wxString::FromUTF8("清空"),
                                             MacIconId::None, MacButtonVariant::Ghost);
        m_clearSelBtn->SetMinHeightDip(26);
        m_clearSelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            for (auto& r : m_visibleRows) r.checked = false;
            if (m_listBox) m_listBox->Refresh(false);
        });
        row->Add(m_clearSelBtn, 0, wxALIGN_CENTER_VERTICAL);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(row, 0, wxEXPAND | wxALL, FromDIP(8));
        m_toolbarCard->SetSizer(wrap);
    }
    root->Add(m_toolbarCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 3. Audit List Card
    m_listCard = new MacCardPanel(this, 10);
    {
        auto* wrap = new wxBoxSizer(wxVERTICAL);
        m_listBox  = new ProjectPartAuditListBox(
            m_listCard, &m_visibleRows,
            [this](size_t r) { toggleRowChecked(r); },
            [this](size_t r) {
                if (m_listBox) m_listBox->SetSelection(static_cast<int>(r));
                openSmartSwapForSelected(true);
            },
            m_dark);
        wrap->Add(m_listBox, 1, wxEXPAND | wxALL, FromDIP(6));
        m_listCard->SetSizer(wrap);
    }
    root->Add(m_listCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 4. Action Footer
    {
        auto* ftr = new wxBoxSizer(wxHORIZONTAL);

        m_locateBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("定位到原理图"),
                                           MacIconId::SearchSpotlight, MacButtonVariant::Capsule);
        m_locateBtn->SetMinHeightDip(30);
        m_locateBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { locateFocusedRow(); });
        ftr->Add(m_locateBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_autoMatchBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("一键自动匹配推荐料号"),
                                              MacIconId::AiSparkles, MacButtonVariant::TintedAccent);
        m_autoMatchBtn->SetMinHeightDip(30);
        m_autoMatchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { autoRematchRecommended(); });
        ftr->Add(m_autoMatchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_refreshBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("重新扫描"),
                                            MacIconId::Refresh, MacButtonVariant::Ghost);
        m_refreshBtn->SetMinHeightDip(30);
        m_refreshBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { reloadFromSchematic(); });
        ftr->Add(m_refreshBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_statusLbl = new wxStaticText(this, wxID_ANY, wxEmptyString);
        ftr->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_smartSwapBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("智能筛选替换选中项..."),
                                              MacIconId::PartsDb, MacButtonVariant::PrimaryAccent);
        m_smartSwapBtn->SetMinHeightDip(30);
        m_smartSwapBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openSmartSwapForSelected(true); });
        ftr->Add(m_smartSwapBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_closeBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("关闭"),
                                          MacIconId::None, MacButtonVariant::Capsule);
        m_closeBtn->SetMinHeightDip(30);
        m_closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
        ftr->Add(m_closeBtn, 0, wxALIGN_CENTER_VERTICAL);

        root->Add(ftr, 0, wxEXPAND | wxALL, FromDIP(14));
    }

    SetSizer(root);
    SetMinSize(FromDIP(wxSize(880, 560)));
    SetSize(FromDIP(wxSize(980, 650)));
    reloadFromSchematic();
    applyTheme(m_dark);
    LixteenApplyAppWindowIcon(this);
    LixteenApplyWindowChromeTheme(this);
    CentreOnParent();
}

void LIXTEEN_PROJECT_PART_AUDIT_DIALOG::reloadFromSchematic()
{
    m_allItems.clear();
    if (!m_host)
    {
        rebuildVisibleRows();
        return;
    }

    nlohmann::json schArr;
    if (!m_host->ListActiveSchematicComponentsJson(schArr) || !schArr.is_array())
    {
        if (m_summaryBadge) m_summaryBadge->SetBadge(wxString::FromUTF8("未检测到打开的原理图"), MacBadgeTone::Warning, true);
        if (m_statusLbl) m_statusLbl->SetLabel(wxString::FromUTF8("请先打开工程原理图后再执行一致性检查"));
        rebuildVisibleRows();
        return;
    }

    const auto& db = m_host->GetPartsDatabase();
    int conflictCnt = 0;
    int differsCnt  = 0;
    int missingCnt  = 0;
    int syncedCnt   = 0;

    for (const auto& j : schArr)
    {
        if (!j.is_object() ||
            lixteen::pcb::ShouldExcludeFromBomOrPos(
                j.value("dnp", false), j.value("exclude_from_bom", false), j.value("value", std::string())))
            continue;

        AuditItem item;
        item.uuid         = j.value("uuid", std::string());
        item.ref          = j.value("ref", std::string());
        item.sheet_name   = j.value("sheet_name", std::string());
        item.lib_id       = j.value("lib_id", std::string());
        item.pin_count    = std::max(1, j.value("pin_count", 2));
        item.value        = j.value("value", std::string());
        item.footprint    = j.value("footprint", std::string());
        item.lcsc_part    = j.value("lcsc_part", std::string());
        item.mpn          = j.value("mpn", std::string());
        item.manufacturer = j.value("manufacturer", std::string());
        item.specs        = j.value("specs", std::string());
        item.part_id      = j.value("part_id", std::string());

        library::SchematicComponentSyncInput in;
        in.ref          = item.ref;
        in.lib_id       = item.lib_id;
        in.value        = item.value;
        in.footprint    = item.footprint;
        in.lcsc_part    = item.lcsc_part;
        in.mpn          = item.mpn;
        in.manufacturer = item.manufacturer;
        in.specs        = item.specs;
        in.part_id      = item.part_id;

        const auto ev = db.EvaluateSchematicSyncStatus(in);
        const auto rm = db.MatchByValueAndFootprint(
            item.ref.empty() ? item.lib_id : item.ref,
            item.value, item.footprint, item.lcsc_part, item.mpn, item.part_id, item.specs);

        if (rm.best_match)
        {
            item.recommended_part_id = rm.best_match->part_id;
            item.recommended_label   = rm.best_match->lcsc_part + " (" + rm.best_match->mpn;
            if (rm.best_match->voltage_rating_v > 0.0)
                item.recommended_label += " · " + FormatVoltageNumber(rm.best_match->voltage_rating_v) + "V";
            item.recommended_label += ")";
        }

        const bool missingFp   = lixteen::util::TrimAscii(item.footprint).empty();
        const bool missingPart = lixteen::util::TrimAscii(item.lcsc_part).empty() &&
                                 lixteen::util::TrimAscii(item.mpn).empty();

        if (ev.state == library::SchematicSyncStateKind::StaleCopyConflict)
        {
            item.issue_kind    = IssueKind::Conflict;
            item.status_badge  = "⚠ 参数/料号冲突";
            item.reason_detail = ev.diff_summary;
            ++conflictCnt;
        }
        else if (ev.state == library::SchematicSyncStateKind::SchematicDiffers)
        {
            item.issue_kind    = IssueKind::Differs;
            item.status_badge  = "⚠ 参数不一致";
            item.reason_detail = ev.diff_summary;
            if (!item.recommended_label.empty()) item.reason_detail += " · 推荐 " + item.recommended_label;
            ++differsCnt;
        }
        else if (ev.state == library::SchematicSyncStateKind::Unlinked || missingFp || missingPart)
        {
            item.issue_kind    = IssueKind::Missing;
            item.status_badge  = missingFp ? "缺封装" : "未绑定料号";
            item.reason_detail = missingFp
                                     ? "未指定 PCB 封装"
                                     : (missingPart ? "缺少 LCSC / MPN 采购料号" : "本地标准库中未匹配到对应料号");
            if (!item.recommended_label.empty()) item.reason_detail += " · 推荐 " + item.recommended_label;
            ++missingCnt;
        }
        else
        {
            item.issue_kind    = IssueKind::Synced;
            item.status_badge  = "✓ 参数一致";
            item.reason_detail = ev.diff_summary;
            ++syncedCnt;
        }

        m_allItems.push_back(std::move(item));
    }

    const int issueTotal = conflictCnt + differsCnt + missingCnt;
    if (m_summaryBadge)
    {
        if (issueTotal > 0)
        {
            m_summaryBadge->SetBadge(
                Wx("共 " + std::to_string(m_allItems.size()) + " 器件 · 异常 " + std::to_string(issueTotal) + " 项"),
                conflictCnt > 0 ? MacBadgeTone::Danger : MacBadgeTone::Warning, true);
        }
        else
        {
            m_summaryBadge->SetBadge(
                Wx("全部 " + std::to_string(m_allItems.size()) + " 个器件参数完全一致"),
                MacBadgeTone::Success, true);
        }
    }

    // If default "only inconsistent" has zero issues, automatically show all components so the table isn't empty
    if (m_filterTab == 0 && issueTotal == 0 && !m_allItems.empty())
    {
        m_filterTab = 3;
        if (m_filterSeg) m_filterSeg->SetSelectedIndex(3);
    }

    rebuildVisibleRows();
}

void LIXTEEN_PROJECT_PART_AUDIT_DIALOG::rebuildVisibleRows()
{
    m_visibleRows.clear();
    const std::string qLow = m_searchCtrl ? ToLowerAscii(lixteen::util::TrimAscii(Utf8(m_searchCtrl->GetValue())))
                                          : std::string();

    auto matchesFilter = [&](const AuditItem& a) -> bool {
        if (m_filterTab == 0 && a.issue_kind == IssueKind::Synced) return false;
        if (m_filterTab == 1 && a.issue_kind != IssueKind::Conflict && a.issue_kind != IssueKind::Differs) return false;
        if (m_filterTab == 2 && a.issue_kind != IssueKind::Missing) return false;
        if (!qLow.empty())
        {
            const std::string hay = ToLowerAscii(
                a.ref + " " + a.value + " " + a.footprint + " " + a.lcsc_part + " " +
                a.mpn + " " + a.specs + " " + a.reason_detail);
            if (hay.find(qLow) == std::string::npos) return false;
        }
        return true;
    };

    if (!m_groupByValPkg)
    {
        for (size_t i = 0; i < m_allItems.size(); ++i)
        {
            const auto& a = m_allItems[i];
            if (!matchesFilter(a)) continue;
            DisplayRow r;
            r.item_indices.push_back(i);
            r.refs_summary        = a.ref + (a.sheet_name.empty() ? "" : (" [" + a.sheet_name + "]"));
            r.value               = a.value;
            r.footprint           = a.footprint;
            r.lcsc_mpn            = a.lcsc_part + (a.mpn.empty() ? "" : (" · " + a.mpn));
            r.issue_kind          = a.issue_kind;
            r.status_badge        = a.status_badge;
            r.reason_detail       = a.reason_detail;
            r.recommended_part_id = a.recommended_part_id;
            m_visibleRows.push_back(std::move(r));
        }
    }
    else
    {
        std::map<std::string, size_t> groupIdx;
        for (size_t i = 0; i < m_allItems.size(); ++i)
        {
            const auto& a = m_allItems[i];
            if (!matchesFilter(a)) continue;
            const std::string key = ToLowerAscii(a.value) + "|" + ToLowerAscii(a.footprint) + "|" +
                                    ToLowerAscii(a.lcsc_part) + "|" + std::to_string(static_cast<int>(a.issue_kind));
            auto it = groupIdx.find(key);
            if (it == groupIdx.end())
            {
                DisplayRow r;
                r.item_indices.push_back(i);
                r.value               = a.value;
                r.footprint           = a.footprint;
                r.lcsc_mpn            = a.lcsc_part + (a.mpn.empty() ? "" : (" · " + a.mpn));
                r.issue_kind          = a.issue_kind;
                r.status_badge        = a.status_badge;
                r.reason_detail       = a.reason_detail;
                r.recommended_part_id = a.recommended_part_id;
                groupIdx[key]         = m_visibleRows.size();
                m_visibleRows.push_back(std::move(r));
            }
            else
            {
                m_visibleRows[it->second].item_indices.push_back(i);
            }
        }
        for (auto& r : m_visibleRows)
        {
            std::string refs;
            const size_t showN = std::min<size_t>(r.item_indices.size(), 5);
            for (size_t k = 0; k < showN; ++k)
            {
                if (k > 0) refs += ", ";
                refs += m_allItems[r.item_indices[k]].ref;
            }
            if (r.item_indices.size() > showN) refs += "...";
            if (r.item_indices.size() > 1) refs += " (×" + std::to_string(r.item_indices.size()) + ")";
            r.refs_summary = refs;
        }
    }

    // Sort highest severity first (Conflict > Differs > Missing > Synced)
    std::stable_sort(m_visibleRows.begin(), m_visibleRows.end(),
                     [](const DisplayRow& a, const DisplayRow& b) {
                         if (a.issue_kind != b.issue_kind)
                             return static_cast<int>(a.issue_kind) > static_cast<int>(b.issue_kind);
                         return a.refs_summary < b.refs_summary;
                     });

    if (m_listBox) m_listBox->RefreshRows();
    if (m_statusLbl)
    {
        size_t totalComps = 0;
        for (const auto& r : m_visibleRows) totalComps += r.item_indices.size();
        m_statusLbl->SetLabel(Wx("当前显示 " + std::to_string(m_visibleRows.size()) + " 组 / " +
                                 std::to_string(totalComps) + " 个器件（双击任意行即可快速筛选替换）"));
    }
}

void LIXTEEN_PROJECT_PART_AUDIT_DIALOG::toggleRowChecked(size_t aRow)
{
    if (aRow >= m_visibleRows.size()) return;
    m_visibleRows[aRow].checked = !m_visibleRows[aRow].checked;
    if (m_listBox) m_listBox->RefreshRow(aRow);
}

void LIXTEEN_PROJECT_PART_AUDIT_DIALOG::openSmartSwapForSelected(bool aUseFocusedRowIfNoneChecked)
{
    if (!m_host || m_visibleRows.empty()) return;

    std::vector<size_t> targetItemIndices;
    for (const auto& r : m_visibleRows)
    {
        if (r.checked)
        {
            targetItemIndices.insert(targetItemIndices.end(), r.item_indices.begin(), r.item_indices.end());
        }
    }
    if (targetItemIndices.empty() && aUseFocusedRowIfNoneChecked && m_listBox)
    {
        const int sel = m_listBox->GetSelection();
        if (sel >= 0 && static_cast<size_t>(sel) < m_visibleRows.size())
        {
            const auto& r = m_visibleRows[static_cast<size_t>(sel)];
            targetItemIndices.insert(targetItemIndices.end(), r.item_indices.begin(), r.item_indices.end());
        }
    }
    if (targetItemIndices.empty())
    {
        if (m_statusLbl) m_statusLbl->SetLabel(wxString::FromUTF8("请先勾选或点选需要替换的器件行"));
        return;
    }

    const AuditItem& seed = m_allItems[targetItemIndices.front()];
    LixteenQuickPartSwapPayload payload;
    payload.ref          = seed.ref;
    payload.lib_id       = seed.lib_id;
    payload.value        = seed.value;
    payload.footprint    = seed.footprint;
    payload.lcsc_part    = seed.lcsc_part;
    payload.mpn          = seed.mpn;
    payload.manufacturer = seed.manufacturer;
    payload.specs        = seed.specs;
    payload.part_id      = seed.part_id;
    payload.pin_count    = seed.pin_count;

    std::string batchTitle;
    if (targetItemIndices.size() > 1)
    {
        std::string refPreview;
        const size_t nShow = std::min<size_t>(targetItemIndices.size(), 4);
        for (size_t i = 0; i < nShow; ++i)
        {
            if (i > 0) refPreview += ", ";
            refPreview += m_allItems[targetItemIndices[i]].ref;
        }
        if (targetItemIndices.size() > nShow) refPreview += "...";
        batchTitle = "批量替换 " + std::to_string(targetItemIndices.size()) + " 个器件 (" + refPreview + ")";
    }

    LIXTEEN_QUICK_PART_SWAP_DIALOG dlg(this, m_host, payload, batchTitle);
    if (dlg.ShowModal() != wxID_OK) return;

    LixteenQuickPartSwapPayload chosen = dlg.GetPayload();
    if (!chosen.footprint.empty())
    {
        const std::string prov = m_host->ProvisionDatabaseFootprintForActiveProject(chosen.footprint);
        if (!prov.empty()) chosen.footprint = prov;
    }

    nlohmann::json updates = nlohmann::json::array();
    for (size_t idx : targetItemIndices)
    {
        const AuditItem& it = m_allItems[idx];
        nlohmann::json u = {
            {"uuid", it.uuid},
            {"ref", it.ref},
            {"value", chosen.value},
            {"footprint", chosen.footprint},
            {"lcsc_part", chosen.lcsc_part},
            {"mpn", chosen.mpn},
            {"manufacturer", chosen.manufacturer},
            {"specs", chosen.specs},
        };
        if (!chosen.package_code.empty()) u["package_code"] = chosen.package_code;
        if (!chosen.part_id.empty()) u["part_id"] = chosen.part_id;
        if (!chosen.datasheet_url.empty()) u["datasheet"] = chosen.datasheet_url;
        updates.push_back(std::move(u));
    }

    int updated = 0;
    if (m_host->BatchUpdateActiveSchematicComponentsJson(
            updates, "Lixteen 全工程批量替换器件参数与封装", &updated))
    {
        reloadFromSchematic();
        if (m_statusLbl)
        {
            m_statusLbl->SetLabel(Wx("✓ 已批量替换 " + std::to_string(updated) + " 个原理图器件（不断线，支持 Ctrl+Z 撤销）"));
        }
    }
}

void LIXTEEN_PROJECT_PART_AUDIT_DIALOG::autoRematchRecommended()
{
    if (!m_host) return;
    const auto& db = m_host->GetPartsDatabase();

    std::vector<size_t> targets;
    for (const auto& r : m_visibleRows)
    {
        if (r.checked)
            targets.insert(targets.end(), r.item_indices.begin(), r.item_indices.end());
    }
    if (targets.empty())
    {
        for (const auto& r : m_visibleRows)
        {
            if (r.issue_kind != IssueKind::Synced)
                targets.insert(targets.end(), r.item_indices.begin(), r.item_indices.end());
        }
    }

    nlohmann::json updates = nlohmann::json::array();
    for (size_t idx : targets)
    {
        const AuditItem& it = m_allItems[idx];
        if (it.recommended_part_id.empty()) continue;
        const auto* part = db.FindPart(it.recommended_part_id);
        if (!part) continue;

        nlohmann::json u = {
            {"uuid", it.uuid},
            {"ref", it.ref},
            {"lcsc_part", part->lcsc_part},
            {"mpn", part->mpn},
            {"manufacturer", part->manufacturer},
            {"package_code", part->package_code},
            {"specs", part->specs},
            {"part_id", part->part_id},
        };
        if (!part->datasheet_url.empty()) u["datasheet"] = part->datasheet_url;
        if (lixteen::util::TrimAscii(it.footprint).empty() && !part->footprint_id.empty())
        {
            const std::string prov = m_host->ProvisionDatabaseFootprintForActiveProject(part->footprint_id);
            u["footprint"]         = prov.empty() ? part->footprint_id : prov;
        }
        updates.push_back(std::move(u));
    }

    if (updates.empty())
    {
        if (m_statusLbl) m_statusLbl->SetLabel(wxString::FromUTF8("当前范围内没有可自动匹配的库料号，请使用「智能筛选替换选中项...」手动指定"));
        return;
    }

    int updated = 0;
    if (m_host->BatchUpdateActiveSchematicComponentsJson(
            updates, "Lixteen 一键重匹配推荐标准库料号", &updated))
    {
        reloadFromSchematic();
        if (m_statusLbl)
        {
            m_statusLbl->SetLabel(Wx("✓ 已一键自动匹配同步 " + std::to_string(updated) + " 个器件的 LCSC / MPN / 封装信息"));
        }
    }
}

void LIXTEEN_PROJECT_PART_AUDIT_DIALOG::locateFocusedRow()
{
    if (!m_host || !m_listBox) return;
    const int sel = m_listBox->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= m_visibleRows.size()) return;
    const auto& r = m_visibleRows[static_cast<size_t>(sel)];
    if (r.item_indices.empty()) return;
    const AuditItem& target = m_allItems[r.item_indices.front()];
    if (m_host->LocateSchematicComponentByUuidOrRef(!target.uuid.empty() ? target.uuid : target.ref))
    {
        if (m_statusLbl) m_statusLbl->SetLabel(Wx("✓ 已在原理图中定位并居中高亮 " + target.ref));
    }
}

void LIXTEEN_PROJECT_PART_AUDIT_DIALOG::applyTheme(bool aDark)
{
    m_dark = aDark;
    const auto pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetForegroundColour(pal.textPrimary);
    StyleStaticTextsRecursive(this, pal);
    if (m_subLbl) m_subLbl->SetForegroundColour(pal.textSecondary);
    if (m_statusLbl) m_statusLbl->SetForegroundColour(pal.accent);
    for (auto* c : {m_toolbarCard, m_listCard})
        if (c) c->SetCardColours(pal.cardBg, pal.hairline);
    if (m_searchCtrl) StyleInputCtrl(m_searchCtrl, pal);
    if (m_summaryBadge) m_summaryBadge->ApplyTheme(aDark);
    if (m_filterSeg) m_filterSeg->ApplyTheme(aDark);
    if (m_listBox) m_listBox->ApplyTheme(aDark);
    for (auto* b : {m_groupToggleBtn, m_selectAllBtn, m_clearSelBtn, m_locateBtn,
                    m_autoMatchBtn, m_refreshBtn, m_smartSwapBtn, m_closeBtn})
        if (b) b->ApplyTheme(aDark);
    Refresh(true);
}

}  // namespace lixteen::wb
