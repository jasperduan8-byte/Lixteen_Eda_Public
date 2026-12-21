#include "kicad_wb/lixteen_project_lib_ingest_dialog.h"
#include "kicad_wb/lixteen_library_v2_modals.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <wx/dcbuffer.h>
#include <wx/dirdlg.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace lixteen::wb
{

namespace
{

inline std::string Utf8(const wxString& s) { return lixteen::wb::SafeUtf8(s); }
using lixteen::util::PathToUtf8;
using lixteen::util::StripLibPrefix;
using lixteen::util::ToLowerAscii;
using lixteen::wb::Wx;

bool ExtractBalanced(std::string_view src, std::size_t startPos, std::string_view& outSlice, std::size_t& outEnd)
{
    if (startPos >= src.size() || src[startPos] != '(') return false;
    int  depth   = 0;
    bool inQuote = false;
    bool escaped = false;
    for (std::size_t i = startPos; i < src.size(); ++i)
    {
        const char ch = src[i];
        if (inQuote)
        {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') inQuote = false;
            continue;
        }
        if (ch == '"') inQuote = true;
        else if (ch == '(') ++depth;
        else if (ch == ')')
        {
            --depth;
            if (depth == 0)
            {
                outSlice = src.substr(startPos, i - startPos + 1);
                outEnd   = i + 1;
                return true;
            }
        }
    }
    return false;
}

/// Parses in-memory `.kicad_mod` text directly into FootprintPreviewGeometry for instant real-vector preview.
library::FootprintPreviewGeometry ParseModTextToPreviewGeometry(std::string_view modText)
{
    library::FootprintPreviewGeometry g;
    if (modText.empty()) return g;
    g.from_real_disk_file = true;

    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    std::size_t pos = 0;
    while ((pos = modText.find("(pad ", pos)) != std::string_view::npos && g.pads.size() < 2048)
    {
        std::string_view sl;
        std::size_t endP = 0;
        if (!ExtractBalanced(modText, pos, sl, endP)) { pos += 5; continue; }
        pos = endP;

        library::FootprintPadPreview pad;
        const std::size_t q1 = sl.find('"');
        const std::size_t q2 = (q1 != std::string_view::npos) ? sl.find('"', q1 + 1) : std::string_view::npos;
        if (q1 != std::string_view::npos && q2 != std::string_view::npos)
            pad.number = std::string(sl.substr(q1 + 1, q2 - q1 - 1));
        pad.is_thru_hole = (sl.find("thru_hole") != std::string_view::npos);
        pad.is_circle    = (sl.find(" circle ") != std::string_view::npos || sl.find(" oval ") != std::string_view::npos);

        if (const auto ap = sl.find("(at "); ap != std::string_view::npos)
        {
            std::istringstream iss{std::string(sl.substr(ap + 4))};
            iss >> pad.x_mm >> pad.y_mm;
            if (!(iss >> pad.rot_deg)) pad.rot_deg = 0.0;
        }
        if (const auto sp = sl.find("(size "); sp != std::string_view::npos)
        {
            std::istringstream iss{std::string(sl.substr(sp + 6))};
            iss >> pad.w_mm >> pad.h_mm;
        }
        if (const auto dp = sl.find("(drill "); dp != std::string_view::npos)
        {
            std::istringstream iss{std::string(sl.substr(dp + 7))};
            std::string tok;
            if (iss >> tok)
            {
                if (tok == "oval") iss >> pad.drill_mm;
                else pad.drill_mm = std::atof(tok.c_str());
            }
        }
        if (pad.w_mm > 0.01 && pad.h_mm > 0.01)
        {
            minX = (std::min)(minX, pad.x_mm - pad.w_mm * 0.5);
            maxX = (std::max)(maxX, pad.x_mm + pad.w_mm * 0.5);
            minY = (std::min)(minY, pad.y_mm - pad.h_mm * 0.5);
            maxY = (std::max)(maxY, pad.y_mm + pad.h_mm * 0.5);
            if (pad.is_thru_hole) ++g.tht_pad_count;
            else ++g.smd_pad_count;
            g.pads.push_back(std::move(pad));
        }
    }

    // Parse silkscreen lines & rects
    pos = 0;
    while ((pos = modText.find("(fp_line ", pos)) != std::string_view::npos && g.silk_lines.size() < 1024)
    {
        std::string_view sl;
        std::size_t endP = 0;
        if (!ExtractBalanced(modText, pos, sl, endP)) { pos += 9; continue; }
        pos = endP;
        if (sl.find("F.SilkS") == std::string_view::npos && sl.find("F.Fab") == std::string_view::npos) continue;
        double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        if (const auto s1 = sl.find("(start "); s1 != std::string_view::npos)
        {
            std::istringstream iss{std::string(sl.substr(s1 + 7))};
            iss >> x1 >> y1;
        }
        if (const auto e1 = sl.find("(end "); e1 != std::string_view::npos)
        {
            std::istringstream iss{std::string(sl.substr(e1 + 5))};
            iss >> x2 >> y2;
            g.silk_lines.push_back({x1, y1, x2, y2});
        }
    }
    pos = 0;
    while ((pos = modText.find("(fp_rect ", pos)) != std::string_view::npos && g.silk_lines.size() + 4 < 1024)
    {
        std::string_view sl;
        std::size_t endP = 0;
        if (!ExtractBalanced(modText, pos, sl, endP)) { pos += 9; continue; }
        pos = endP;
        if (sl.find("F.SilkS") == std::string_view::npos && sl.find("F.Fab") == std::string_view::npos) continue;
        double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        if (const auto s1 = sl.find("(start "); s1 != std::string_view::npos)
        {
            std::istringstream iss{std::string(sl.substr(s1 + 7))};
            iss >> x1 >> y1;
        }
        if (const auto e1 = sl.find("(end "); e1 != std::string_view::npos)
        {
            std::istringstream iss{std::string(sl.substr(e1 + 5))};
            iss >> x2 >> y2;
            g.silk_lines.push_back({x1, y1, x2, y1});
            g.silk_lines.push_back({x2, y1, x2, y2});
            g.silk_lines.push_back({x2, y2, x1, y2});
            g.silk_lines.push_back({x1, y2, x1, y1});
        }
    }

    if (maxX > minX && maxY > minY)
    {
        g.body_w_mm  = maxX - minX;
        g.body_h_mm  = maxY - minY;
        g.crtyd_w_mm = g.body_w_mm + 0.5;
        g.crtyd_h_mm = g.body_h_mm + 0.5;
    }
    return g;
}

}  // namespace

class ProjectIngestListBox : public wxVListBox
{
public:
    ProjectIngestListBox(LIXTEEN_PROJECT_LIB_INGEST_DIALOG* aOwner, wxWindow* aParent)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_owner(aOwner)
    {
        Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
            if (m_owner) m_owner->loadSelectedRowIntoEditor();
        });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& e) {
            const int row = VirtualHitTest(e.GetPosition().y);
            if (row >= 0 && m_owner && static_cast<size_t>(row) < m_owner->m_filteredIndices.size())
            {
                SetSelection(row);
                if (e.GetPosition().x <= FromDIP(40))
                {
                    m_owner->toggleRowSelection(m_owner->m_filteredIndices[static_cast<size_t>(row)]);
                    return;
                }
                m_owner->loadSelectedRowIntoEditor();
            }
            e.Skip();
        });
        Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& e) {
            const int row = VirtualHitTest(e.GetPosition().y);
            if (row >= 0 && m_owner && static_cast<size_t>(row) < m_owner->m_filteredIndices.size())
                m_owner->toggleRowSelection(m_owner->m_filteredIndices[static_cast<size_t>(row)]);
        });
    }

    void RefreshCount()
    {
        SetItemCount(m_owner ? m_owner->m_filteredIndices.size() : 0);
        Refresh(false);
    }

    void ApplyTheme(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        const auto pal = GetMacPalette(aMode);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
        Refresh(false);
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(56)); }

    void OnDrawBackground(wxDC& dc, const wxRect& r, size_t n) const override
    {
        const auto pal = GetMacPalette(m_mode);
        dc.SetBrush(wxBrush(IsSelected(n) ? pal.accentSoftBg : pal.surfaceBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(r);
        dc.SetPen(wxPen(pal.hairline, 1));
        dc.DrawLine(r.x + FromDIP(8), r.GetBottom(), r.GetRight() - FromDIP(8), r.GetBottom());
    }

    void OnDrawItem(wxDC& dc, const wxRect& r, size_t n) const override
    {
        if (!m_owner || n >= m_owner->m_filteredIndices.size()) return;
        const auto& it  = m_owner->m_plan.items[m_owner->m_filteredIndices[n]];
        const auto  pal = GetMacPalette(m_mode);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // Checkbox
        const double cbSz = FromDIP(15);
        const double cbX  = r.x + FromDIP(12);
        const double cbY  = r.y + (r.height - cbSz) * 0.5;
        gc->SetBrush(wxBrush(it.selected ? pal.accent : pal.subBarBg));
        gc->SetPen(wxPen(it.selected ? pal.accent : pal.btnCapsuleBorder, 1.2));
        gc->DrawRoundedRectangle(cbX, cbY, cbSz, cbSz, FromDIP(4));
        if (it.selected)
        {
            gc->SetPen(wxPen(*wxWHITE, 1.8));
            gc->StrokeLine(cbX + cbSz * 0.22, cbY + cbSz * 0.52, cbX + cbSz * 0.44, cbY + cbSz * 0.74);
            gc->StrokeLine(cbX + cbSz * 0.44, cbY + cbSz * 0.74, cbX + cbSz * 0.78, cbY + cbSz * 0.28);
        }

        const wxFont smFont   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        const wxFont boldFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD);

        const int xKind = r.x + FromDIP(36);
        const int xName = xKind + FromDIP(52);
        const int xStat = r.GetRight() - FromDIP(116);

        const bool isFp = (it.kind == library::IngestItemKind::Footprint);
        gc->SetFont(boldFont, isFp ? pal.accentBlue : pal.accentViolet);
        double kw = 0.0, kh = 0.0;
        gc->GetTextExtent(Wx(isFp ? "封装" : "器件"), &kw, &kh);
        gc->DrawText(Wx(isFp ? "封装" : "器件"), xKind, r.y + (r.height - kh) * 0.5);

        // Line 1: standardized target name (or targeted standard library replacement arrow)
        const std::string line1 =
            (it.replace_standard_target && !it.replace_target_id.empty())
                ? (it.original_name + " → " + it.replace_target_id)
                : it.standardized_name;
        gc->SetFont(boldFont, pal.textPrimary);
        double l1w = 0.0, l1h = 0.0;
        gc->GetTextExtent(Wx(line1), &l1w, &l1h);
        const double y1 = r.y + FromDIP(6);
        gc->Clip(xName, r.y + FromDIP(2), (std::max)(40, xStat - xName - FromDIP(8)), l1h + FromDIP(8));
        gc->DrawText(Wx(line1), xName, y1);
        gc->ResetClip();

        // Line 2: original name + pins/3D/category
        gc->SetFont(smFont, pal.textSecondary);
        std::string sub = it.original_name + " · " + std::to_string(it.pin_count) + "P";
        if (isFp && !it.source_3d_path.empty()) sub += " · 含3D";
        else if (!isFp && !it.mapped_footprint_fpid.empty()) sub += " · " + StripLibPrefix(it.mapped_footprint_fpid);
        const double y2 = y1 + l1h + FromDIP(4);
        gc->Clip(xName, y2 - FromDIP(2), (std::max)(40, xStat - xName - FromDIP(8)),
                 (std::max)(16.0, r.GetBottom() - y2 + FromDIP(2)));
        gc->DrawText(Wx(sub), xName, y2);
        gc->ResetClip();

        // Status label on right
        wxString statTxt;
        wxColour statFg = pal.textSecondary;
        if (it.replace_standard_target && it.selected)
        {
            const bool validTarget = !it.replace_target_id.empty() && m_owner->m_host &&
                                     library::ValidateStandardLibraryReplacement(
                                         it, it.replace_target_id, m_owner->m_host->GetPartsDatabase())
                                         .ok;
            statTxt = Wx(validTarget ? "替换标准库" : "校验未通过");
            statFg  = validTarget ? pal.accentBlue : pal.statusRed;
        }
        else if (it.lrc_error_count > 0)
        {
            statTxt = Wx("LRC 异常");
            statFg  = pal.statusRed;
        }
        else if (it.status == library::IngestItemStatus::MissingInLibrary)
        {
            statTxt = Wx("缺失 · 新增");
            statFg  = pal.statusGreen;
        }
        else if (it.status == library::IngestItemStatus::ExistsWithDiff)
        {
            statTxt = Wx(it.selected ? "有差异 · 替换" : "有差异");
            statFg  = pal.statusAmber;
        }
        else
        {
            statTxt = Wx(it.selected ? "一致 · 覆盖" : "已存在");
            statFg  = pal.textSecondary;
        }
        gc->SetFont(boldFont, statFg);
        gc->DrawText(statTxt, xStat, r.y + FromDIP(12));
    }

private:
    LIXTEEN_PROJECT_LIB_INGEST_DIALOG* m_owner = nullptr;
    LIXTEEN_THEME_MODE                 m_mode  = LIXTEEN_THEME_MODE::DARK;
};

LIXTEEN_PROJECT_LIB_INGEST_DIALOG::LIXTEEN_PROJECT_LIB_INGEST_DIALOG(wxWindow*                    aParent,
                                                                     LIXTEEN_WORKBENCH_HOST*      aHost,
                                                                     const std::filesystem::path& aInitialProjectDir)
    : wxDialog(aParent, wxID_ANY,
               Wx("工程入库"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_themeMode(aHost ? aHost->GetWorkbenchThemeMode() : LIXTEEN_THEME_MODE::DARK)
    , m_projectDir(aInitialProjectDir)
{
    if (m_projectDir.empty() && m_host && m_host->ActiveWorkspaceProject())
        m_projectDir = m_host->ActiveWorkspaceProject()->project_dir;

    std::error_code ec;
    m_tempPreviewSymPath = std::filesystem::temp_directory_path(ec) /
                           ("lixteen_ingest_preview_" +
                            std::to_string(reinterpret_cast<std::uintptr_t>(this)) + ".kicad_sym");

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Header + directory selector
    {
        auto* topRow = new wxBoxSizer(wxHORIZONTAL);
        m_titleLbl   = new wxStaticText(this, wxID_ANY, Wx("工程入库"));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
        topRow->Add(m_titleLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));

        m_dirCard    = new MacCardPanel(this, 8);
        auto* dRow   = new wxBoxSizer(wxHORIZONTAL);
        m_dirPathLbl = new wxStaticText(
            m_dirCard, wxID_ANY,
            Wx(m_projectDir.empty() ? "请选择工程目录..." : PathToUtf8(m_projectDir)),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
        dRow->Add(m_dirPathLbl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));

        m_browseDirBtn = new MacToolbarButton(m_dirCard, wxID_ANY, Wx("浏览..."),
                                              MacIconId::OpenFolder, MacButtonVariant::Capsule);
        m_browseDirBtn->SetMinHeightDip(24);
        m_browseDirBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            wxDirDialog dd(this, Wx("选择要入库的工程目录"), Wx(PathToUtf8(m_projectDir)));
            if (dd.ShowModal() == wxID_OK)
                scanDirectory(std::filesystem::path(dd.GetPath().wc_str()));
        });
        dRow->Add(m_browseDirBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(4));

        m_rescanBtn = new MacToolbarButton(m_dirCard, wxID_ANY, Wx("重新扫描"),
                                           MacIconId::Refresh, MacButtonVariant::TintedAccent);
        m_rescanBtn->SetMinHeightDip(24);
        m_rescanBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_projectDir.empty()) scanDirectory(m_projectDir);
        });
        dRow->Add(m_rescanBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(4));
        m_dirCard->SetSizer(dRow);
        topRow->Add(m_dirCard, 1, wxALIGN_CENTER_VERTICAL);
        root->Add(topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
    }

    // Summary badges + filter bar
    {
        auto* bar = new wxBoxSizer(wxHORIZONTAL);
        m_totalBadge    = new MacStatusBadge(this, Wx("共 0"), MacBadgeTone::Neutral, false);
        m_missingBadge  = new MacStatusBadge(this, Wx("缺失 0"), MacBadgeTone::Success, true);
        m_diffBadge     = new MacStatusBadge(this, Wx("差异 0"), MacBadgeTone::Warning, true);
        m_selectedBadge = new MacStatusBadge(this, Wx("已勾 0"), MacBadgeTone::Accent, false);
        bar->Add(m_totalBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        bar->Add(m_missingBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        bar->Add(m_diffBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        bar->Add(m_selectedBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_filterSeg = new MacSegmentedControl(
            this, wxID_ANY,
            {{MacIconId::None, Wx("全部"), {}}, {MacIconId::None, Wx("缺失"), {}},
             {MacIconId::None, Wx("有差异"), {}}, {MacIconId::None, Wx("已勾"), {}}});
        m_filterSeg->SetSegmentMetricsDip(58, 25);
        m_filterSeg->SetOnChanged([this](int idx) {
            m_filterMode = idx;
            rebuildFilteredIndices();
        });
        bar->Add(m_filterSeg, 0, wxALIGN_CENTER_VERTICAL);
        bar->AddStretchSpacer(1);

        m_selMissingBtn = new MacToolbarButton(this, wxID_ANY, Wx("仅勾缺失"), MacIconId::None, MacButtonVariant::Capsule);
        m_selMissingBtn->SetMinHeightDip(24);
        m_selMissingBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            for (auto& it : m_plan.items)
            {
                it.selected         = (it.status == library::IngestItemStatus::MissingInLibrary);
                it.replace_existing = false;
            }
            if (m_listBox) m_listBox->Refresh();
            updateSummaryBadges();
        });
        bar->Add(m_selMissingBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_selAllBtn = new MacToolbarButton(this, wxID_ANY, Wx("全选"), MacIconId::None, MacButtonVariant::Capsule);
        m_selAllBtn->SetMinHeightDip(24);
        m_selAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            for (auto& it : m_plan.items)
            {
                it.selected         = true;
                it.replace_existing = (it.status != library::IngestItemStatus::MissingInLibrary);
            }
            if (m_listBox) m_listBox->Refresh();
            updateSummaryBadges();
        });
        bar->Add(m_selAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_selNoneBtn = new MacToolbarButton(this, wxID_ANY, Wx("全不选"), MacIconId::None, MacButtonVariant::Ghost);
        m_selNoneBtn->SetMinHeightDip(24);
        m_selNoneBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            for (auto& it : m_plan.items)
            {
                it.selected         = false;
                it.replace_existing = false;
            }
            if (m_listBox) m_listBox->Refresh();
            updateSummaryBadges();
        });
        bar->Add(m_selNoneBtn, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(bar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    }

    // Main Split: Left List + Right Live Real-Vector Preview & Category Editor
    {
        auto* splitRow = new wxBoxSizer(wxHORIZONTAL);

        m_listCard  = new MacCardPanel(this, 10);
        auto* tblSz = new wxBoxSizer(wxVERTICAL);
        m_headerBar = new wxPanel(m_listCard, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(26)), wxNO_BORDER);
        m_headerBar->SetMinSize(wxSize(-1, FromDIP(26)));
        m_headerBar->SetBackgroundStyle(wxBG_STYLE_PAINT);
        m_headerBar->Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
            wxAutoBufferedPaintDC dc(m_headerBar);
            const auto pal = GetMacPalette(m_themeMode);
            const wxSize sz = m_headerBar->GetClientSize();
            dc.SetBackground(wxBrush(pal.subBarBg));
            dc.Clear();
            dc.SetPen(wxPen(pal.hairline, 1));
            dc.DrawLine(0, sz.y - 1, sz.x, sz.y - 1);
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            wxFont hf = GetFont();
            hf.SetPointSize(8);
            hf.SetWeight(wxFONTWEIGHT_BOLD);
            gc->SetFont(hf, pal.textSecondary);
            const int y = FromDIP(5);
            gc->DrawText(Wx("选"), FromDIP(13), y);
            gc->DrawText(Wx("类型"), FromDIP(36), y);
            gc->DrawText(Wx("入库名称 / 工程原名"), FromDIP(88), y);
            gc->DrawText(Wx("状态"), sz.x - FromDIP(116), y);
        });
        tblSz->Add(m_headerBar, 0, wxEXPAND);

        m_listBox = new ProjectIngestListBox(this, m_listCard);
        tblSz->Add(m_listBox, 1, wxEXPAND | wxALL, FromDIP(2));
        m_listCard->SetSizer(tblSz);
        splitRow->Add(m_listCard, 1, wxEXPAND | wxRIGHT, FromDIP(10));

        // Right Preview & Inspector Card
        m_previewCard = new MacCardPanel(this, 10);
        m_previewCard->SetMinSize(wxSize(FromDIP(415), -1));
        auto* prSz = new wxBoxSizer(wxVERTICAL);

        const bool dark = GetMacPalette(m_themeMode).dark;
        m_symPreview = new PartSymbolPreviewCanvas(m_previewCard, 146, dark, true);
        prSz->Add(m_symPreview, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        m_fpPreview = new FootprintPreviewCanvas(m_previewCard, 146, dark, true);
        prSz->Add(m_fpPreview, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        auto* lrcRow = new wxBoxSizer(wxHORIZONTAL);
        m_lrcBadge   = new MacStatusBadge(m_previewCard, Wx("LRC 就绪"), MacBadgeTone::Neutral, true);
        lrcRow->Add(m_lrcBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_editInfoLbl = new wxStaticText(m_previewCard, wxID_ANY, Wx("选中左侧条目核对矢量预览"),
                                         wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_editInfoLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        lrcRow->Add(m_editInfoLbl, 1, wxALIGN_CENTER_VERTICAL);
        prSz->Add(lrcRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        auto* formGrid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
        formGrid->AddGrowableCol(1, 1);

        formGrid->Add(new wxStaticText(m_previewCard, wxID_ANY, Wx("入库方式:")), 0, wxALIGN_CENTER_VERTICAL);
        m_editModeSeg = new MacSegmentedControl(
            m_previewCard, wxID_ANY,
            {{MacIconId::None, Wx("新增到自建库"), {}}, {MacIconId::None, Wx("替换标准库"), {}}});
        m_editModeSeg->SetSegmentMetricsDip(110, 25);
        m_editModeSeg->SetOnChanged([this](int idx) {
            if (m_updatingEditor || !m_listBox) return;
            const int sel = m_listBox->GetSelection();
            if (sel < 0 || static_cast<size_t>(sel) >= m_filteredIndices.size()) return;
            auto& it = m_plan.items[m_filteredIndices[static_cast<size_t>(sel)]];
            it.replace_standard_target = (idx == 1);
            if (it.replace_standard_target)
            {
                it.selected = true;
                if (it.replace_target_id.empty() && !it.suggested_standard_target_id.empty())
                    it.replace_target_id = it.suggested_standard_target_id;
            }
            updateStandardReplaceControls(&it);
            updateSummaryBadges();
            m_listBox->RefreshRow(sel);
        });
        formGrid->Add(m_editModeSeg, 1, wxEXPAND);

        formGrid->Add(new wxStaticText(m_previewCard, wxID_ANY, Wx("替换目标:")), 0, wxALIGN_CENTER_VERTICAL);
        m_editStdTargetBtn = new MacToolbarButton(m_previewCard, wxID_ANY, Wx("选择标准库目标..."),
                                                  MacIconId::None, MacButtonVariant::TintedAccent);
        m_editStdTargetBtn->SetHasDropdown(true);
        m_editStdTargetBtn->SetMinHeightDip(25);
        m_editStdTargetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openStandardTargetPickerMenu(); });
        formGrid->Add(m_editStdTargetBtn, 1, wxEXPAND);

        formGrid->Add(new wxStaticText(m_previewCard, wxID_ANY, Wx("目标分类:")), 0, wxALIGN_CENTER_VERTICAL);
        m_editCatBtn = new MacToolbarButton(m_previewCard, wxID_ANY, Wx("未分类"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_editCatBtn->SetHasDropdown(true);
        m_editCatBtn->SetMinHeightDip(25);
        m_editCatBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openCategoryPickerMenu(); });
        formGrid->Add(m_editCatBtn, 1, wxEXPAND);

        formGrid->Add(new wxStaticText(m_previewCard, wxID_ANY, Wx("入库名称:")), 0, wxALIGN_CENTER_VERTICAL);
        m_editStdNameCtrl = new wxTextCtrl(m_previewCard, wxID_ANY);
        m_editStdNameCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            if (m_updatingEditor || !m_listBox) return;
            const int sel = m_listBox->GetSelection();
            if (sel < 0 || static_cast<size_t>(sel) >= m_filteredIndices.size()) return;
            auto& it = m_plan.items[m_filteredIndices[static_cast<size_t>(sel)]];
            it.standardized_name = Utf8(m_editStdNameCtrl->GetValue());
            m_listBox->RefreshRow(sel);
        });
        formGrid->Add(m_editStdNameCtrl, 1, wxEXPAND);
        prSz->Add(formGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        m_editSymGraphOnlyBtn = new MacToolbarButton(
            m_previewCard, wxID_ANY, Wx("☑ 仅替换标准符号图形（不额外生成重复器件）"),
            MacIconId::None, MacButtonVariant::Capsule);
        m_editSymGraphOnlyBtn->SetMinHeightDip(24);
        m_editSymGraphOnlyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_listBox) return;
            const int sel = m_listBox->GetSelection();
            if (sel < 0 || static_cast<size_t>(sel) >= m_filteredIndices.size()) return;
            auto& it = m_plan.items[m_filteredIndices[static_cast<size_t>(sel)]];
            it.symbol_replace_graphics_only = !it.symbol_replace_graphics_only;
            updateStandardReplaceControls(&it);
        });
        m_editSymGraphOnlyBtn->Hide();
        prSz->Add(m_editSymGraphOnlyBtn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        m_replaceGuardLbl = new wxStaticText(m_previewCard, wxID_ANY, wxEmptyString);
        LixteenSetWindowFontRole(m_replaceGuardLbl, LIXTEEN_FONT_ROLE::CAPTION);
        m_replaceGuardLbl->Hide();
        prSz->Add(m_replaceGuardLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        prSz->AddStretchSpacer(1);
        m_editToggleBtn = new MacToolbarButton(m_previewCard, wxID_ANY, Wx("切换勾选"),
                                               MacIconId::SyncEco, MacButtonVariant::Capsule);
        m_editToggleBtn->SetMinHeightDip(26);
        m_editToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_listBox) return;
            const int sel = m_listBox->GetSelection();
            if (sel >= 0 && static_cast<size_t>(sel) < m_filteredIndices.size())
                toggleRowSelection(m_filteredIndices[static_cast<size_t>(sel)]);
        });
        prSz->Add(m_editToggleBtn, 0, wxEXPAND | wxALL, FromDIP(10));

        m_previewCard->SetSizer(prSz);
        splitRow->Add(m_previewCard, 0, wxEXPAND);
        root->Add(splitRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    }

    // Footer: Opt-in Redirect Toggle (UNCHECKED by default!) + Actions
    {
        auto* foot = new wxBoxSizer(wxHORIZONTAL);

        m_redirectToggleBtn = new MacToolbarButton(
            this, wxID_ANY, Wx("○ 同时将当前工程引用重定向到全局库"),
            MacIconId::None, MacButtonVariant::Capsule);
        m_redirectToggleBtn->SetMinHeightDip(28);
        m_redirectToggleBtn->SetActive(false);
        m_redirectToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_plan.redirect_project_references = !m_plan.redirect_project_references;
            m_redirectToggleBtn->SetActive(m_plan.redirect_project_references);
            m_redirectToggleBtn->SetLabel(Wx(m_plan.redirect_project_references
                                                 ? "✓ 同时将当前工程引用重定向到全局库"
                                                 : "○ 同时将当前工程引用重定向到全局库"));
            Layout();
        });
        foot->Add(m_redirectToggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_statusLbl = new wxStaticText(this, wxID_ANY, Wx("就绪"),
                                       wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        foot->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_cancelBtn = new MacToolbarButton(this, wxID_CANCEL, Wx("取消"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_cancelBtn->SetMinHeightDip(30);
        m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        foot->Add(m_cancelBtn, 0, wxRIGHT, FromDIP(8));

        m_commitBtn = new MacToolbarButton(this, wxID_OK, Wx("入库已勾选项"),
                                           MacIconId::Save, MacButtonVariant::PrimaryAccent);
        m_commitBtn->SetMinHeightDip(30);
        m_commitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onCommitIngest(); });
        foot->Add(m_commitBtn, 0);

        root->Add(foot, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));
    }

    SetSizer(root);
    FitAndClampDialogToDisplay(this, wxSize(1120, 700), wxSize(920, 580));
    applyTheme();

    if (!m_projectDir.empty()) scanDirectory(m_projectDir);
}

LIXTEEN_PROJECT_LIB_INGEST_DIALOG::~LIXTEEN_PROJECT_LIB_INGEST_DIALOG()
{
    std::error_code ec;
    if (!m_tempPreviewSymPath.empty()) std::filesystem::remove(m_tempPreviewSymPath, ec);
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::applyTheme()
{
    const auto pal  = GetMacPalette(m_themeMode);
    const bool dark = pal.dark;
    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, dark);

    if (m_dirCard) m_dirCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_listCard) m_listCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_previewCard) m_previewCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_listBox) m_listBox->ApplyTheme(m_themeMode);
    if (m_headerBar) m_headerBar->SetBackgroundColour(pal.subBarBg);
    if (m_symPreview) m_symPreview->ApplyTheme(dark);
    if (m_fpPreview) m_fpPreview->ApplyTheme(dark);

    std::function<void(wxWindow*, const wxColour&)> walk = [&](wxWindow* w, const wxColour& bg) {
        if (!w) return;
        wxColour myBg = bg;
        if (dynamic_cast<MacCardPanel*>(w)) myBg = pal.surfaceBg;
        if (auto* b = dynamic_cast<MacToolbarButton*>(w)) { b->SetBackgroundColour(bg); b->ApplyTheme(dark); }
        else if (auto* seg = dynamic_cast<MacSegmentedControl*>(w)) { seg->SetBackgroundColour(bg); seg->ApplyTheme(dark); }
        else if (auto* bdg = dynamic_cast<MacStatusBadge*>(w)) { bdg->SetBackgroundColour(bg); bdg->ApplyTheme(dark); }
        else if (auto* st = dynamic_cast<wxStaticText*>(w)) {
            st->SetBackgroundColour(bg);
            st->SetForegroundColour((st == m_editInfoLbl || st == m_statusLbl) ? pal.textSecondary : pal.textPrimary);
        }
        else if (auto* tc = dynamic_cast<wxTextCtrl*>(w)) {
            tc->SetBackgroundColour(pal.surfaceBg);
            tc->SetForegroundColour(pal.textPrimary);
        }
        for (wxWindowList::compatibility_iterator n = w->GetChildren().GetFirst(); n; n = n->GetNext())
            walk(n->GetData(), myBg);
    };
    walk(this, pal.chromeBg);
    Refresh(false);
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::setStatus(const wxString& aMsg, bool aWarn)
{
    if (!m_statusLbl) return;
    const auto pal = GetMacPalette(m_themeMode);
    m_statusLbl->SetForegroundColour(aWarn ? pal.statusAmber : pal.textSecondary);
    m_statusLbl->SetLabel(aMsg);
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::scanDirectory(const std::filesystem::path& aDir)
{
    if (!m_host) return;
    m_projectDir = aDir;
    if (m_dirPathLbl) m_dirPathLbl->SetLabel(Wx(PathToUtf8(aDir)));
    const bool keepRedirect = m_plan.redirect_project_references;
    m_plan = library::ScanProjectForLibraryIngest(aDir, m_host->GetPartsDatabase());
    m_plan.redirect_project_references = keepRedirect;
    rebuildFilteredIndices();
    updateSummaryBadges();
    setStatus(Wx("共扫描 " + std::to_string(m_plan.items.size()) + " 项（缺失 " +
                 std::to_string(m_plan.missing_count) + " 项默认已勾）"));
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::rebuildFilteredIndices()
{
    m_filteredIndices.clear();
    for (std::size_t i = 0; i < m_plan.items.size(); ++i)
    {
        const auto& it = m_plan.items[i];
        if (m_filterMode == 1 && it.status != library::IngestItemStatus::MissingInLibrary) continue;
        if (m_filterMode == 2 && it.status != library::IngestItemStatus::ExistsWithDiff) continue;
        if (m_filterMode == 3 && !it.selected) continue;
        m_filteredIndices.push_back(i);
    }
    if (m_listBox)
    {
        m_listBox->RefreshCount();
        m_listBox->SetSelection(m_filteredIndices.empty() ? wxNOT_FOUND : 0);
    }
    loadSelectedRowIntoEditor();
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::updateSummaryBadges()
{
    int selCnt = 0;
    for (const auto& it : m_plan.items)
        if (it.selected) ++selCnt;
    if (m_totalBadge) m_totalBadge->SetBadge(Wx("共 " + std::to_string(m_plan.items.size())), MacBadgeTone::Neutral, false);
    if (m_missingBadge) m_missingBadge->SetBadge(Wx("缺失 " + std::to_string(m_plan.missing_count)), MacBadgeTone::Success, true);
    if (m_diffBadge) m_diffBadge->SetBadge(Wx("差异 " + std::to_string(m_plan.existing_count)), MacBadgeTone::Warning, true);
    if (m_selectedBadge) m_selectedBadge->SetBadge(Wx("已勾 " + std::to_string(selCnt)), MacBadgeTone::Accent, false);
    if (m_commitBtn) m_commitBtn->SetLabel(Wx("入库 " + std::to_string(selCnt) + " 项"));
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::loadSelectedRowIntoEditor()
{
    if (!m_listBox) return;
    const int sel = m_listBox->GetSelection();
    m_updatingEditor = true;
    if (sel < 0 || static_cast<size_t>(sel) >= m_filteredIndices.size())
    {
        if (m_editInfoLbl) m_editInfoLbl->SetLabel(Wx("未选择条目"));
        if (m_editStdNameCtrl) m_editStdNameCtrl->ChangeValue(wxEmptyString);
        if (m_symPreview) m_symPreview->SetPartSymbol(nullptr, 1);
        if (m_fpPreview) m_fpPreview->SetData(nullptr, library::FootprintPreviewGeometry{});
        updateStandardReplaceControls(nullptr);
        m_updatingEditor = false;
        return;
    }

    const auto& it = m_plan.items[m_filteredIndices[static_cast<size_t>(sel)]];
    if (m_editInfoLbl) m_editInfoLbl->SetLabel(Wx(it.diff_summary));
    if (m_editStdNameCtrl) m_editStdNameCtrl->ChangeValue(Wx(it.standardized_name));
    updateStandardReplaceControls(&it);

    if (m_lrcBadge)
    {
        if (it.lrc_error_count > 0)
            m_lrcBadge->SetBadge(Wx("LRC 异常 (" + std::to_string(it.lrc_error_count) + ")"), MacBadgeTone::Danger, true);
        else if (it.lrc_warning_count > 0)
            m_lrcBadge->SetBadge(Wx("LRC 警告 (" + std::to_string(it.lrc_warning_count) + ")"), MacBadgeTone::Warning, true);
        else
            m_lrcBadge->SetBadge(Wx("LRC 通过"), MacBadgeTone::Success, true);
    }

    if (m_editCatBtn)
    {
        const bool isSym = (it.kind == library::IngestItemKind::SymbolAndPart);
        m_editCatBtn->Enable(isSym);
        std::string catDisp = isSym ? it.category : it.package_family;
        if (isSym && m_host)
        {
            if (auto c = m_host->GetPartsDatabase().FindCategory(it.category))
                catDisp = c->display_name;
        }
        m_editCatBtn->SetLabel(Wx(catDisp.empty() ? "未分类" : catDisp));
    }

    // Real-vector live preview for BOTH Symbol and Footprint!
    const library::ProjectIngestItem* fpItem = nullptr;
    if (it.kind == library::IngestItemKind::Footprint)
    {
        fpItem = &it;
        if (m_symPreview) m_symPreview->SetPartSymbol(nullptr, 1);
    }
    else
    {
        if (m_symPreview && !it.raw_sym_block.empty() && !m_tempPreviewSymPath.empty())
        {
            std::ofstream ofs(m_tempPreviewSymPath, std::ios::binary | std::ios::trunc);
            if (ofs.is_open())
            {
                ofs << "(kicad_symbol_lib (version 20251024)\n" << it.raw_sym_block << "\n)\n";
                ofs.close();
                m_symPreview->SetSymbolById(it.original_name, it.value, 1, PathToUtf8(m_tempPreviewSymPath));
            }
        }
        const std::string wantStem = ToLowerAscii(StripLibPrefix(it.mapped_footprint_fpid));
        if (!wantStem.empty())
        {
            for (const auto& cand : m_plan.items)
            {
                if (cand.kind == library::IngestItemKind::Footprint &&
                    (ToLowerAscii(cand.standardized_name) == wantStem || ToLowerAscii(cand.original_name) == wantStem))
                {
                    fpItem = &cand;
                    break;
                }
            }
        }
    }

    if (m_fpPreview)
    {
        if (fpItem && !fpItem->sanitized_mod_text.empty())
        {
            library::FootprintRecord tmpRec;
            tmpRec.footprint_id   = fpItem->standardized_name;
            tmpRec.standard_code  = fpItem->standardized_name;
            tmpRec.display_name   = fpItem->standardized_name;
            tmpRec.package_family = fpItem->package_family;
            tmpRec.mount_type     = fpItem->mount_type;
            tmpRec.pin_count      = fpItem->pin_count;
            tmpRec.pitch_mm       = fpItem->pitch_mm;
            tmpRec.body_w_mm      = fpItem->body_w_mm;
            tmpRec.body_h_mm      = fpItem->body_h_mm;
            tmpRec.model_3d_path  = fpItem->source_3d_path;
            m_fpPreview->SetData(&tmpRec, ParseModTextToPreviewGeometry(fpItem->sanitized_mod_text));
        }
        else if (m_host && !it.mapped_footprint_fpid.empty())
        {
            if (const auto* dbFp = m_host->GetPartsDatabase().FindFootprint(it.mapped_footprint_fpid))
                m_fpPreview->SetData(dbFp, m_host->GetPartsDatabase().GetFootprintPreview(dbFp->footprint_id));
            else
                m_fpPreview->SetData(nullptr, library::FootprintPreviewGeometry{});
        }
        else
        {
            m_fpPreview->SetData(nullptr, library::FootprintPreviewGeometry{});
        }
    }

    if (m_previewCard) m_previewCard->Layout();
    m_updatingEditor = false;
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::updateStandardReplaceControls(const library::ProjectIngestItem* aItem)
{
    const auto pal = GetMacPalette(m_themeMode);
    if (!aItem)
    {
        if (m_editModeSeg) { m_editModeSeg->SetSelectedIndex(0); m_editModeSeg->Enable(false); }
        if (m_editStdTargetBtn) { m_editStdTargetBtn->SetLabel(Wx("选择标准库目标...")); m_editStdTargetBtn->Enable(false); }
        if (m_editStdNameCtrl) m_editStdNameCtrl->Enable(false);
        if (m_editSymGraphOnlyBtn) m_editSymGraphOnlyBtn->Hide();
        if (m_replaceGuardLbl) m_replaceGuardLbl->Hide();
        if (m_previewCard) m_previewCard->Layout();
        return;
    }

    const bool isRepl = aItem->replace_standard_target;
    const bool isSym  = (aItem->kind == library::IngestItemKind::SymbolAndPart);

    if (m_editModeSeg)
    {
        m_editModeSeg->Enable(true);
        m_editModeSeg->SetSelectedIndex(isRepl ? 1 : 0);
    }
    if (m_editStdTargetBtn)
    {
        m_editStdTargetBtn->Enable(isRepl);
        std::string lbl;
        if (!aItem->replace_target_id.empty())
            lbl = aItem->replace_target_id;
        else if (!aItem->suggested_standard_target_id.empty())
            lbl = "推荐: " + aItem->suggested_standard_target_id;
        else
            lbl = isSym ? "选择标准符号目标..." : "选择标准封装目标...";
        m_editStdTargetBtn->SetLabel(Wx(lbl));
    }
    if (m_editStdNameCtrl)
    {
        m_editStdNameCtrl->Enable(!isRepl);
    }
    if (m_editSymGraphOnlyBtn)
    {
        m_editSymGraphOnlyBtn->Show(isRepl && isSym);
        m_editSymGraphOnlyBtn->SetActive(aItem->symbol_replace_graphics_only);
        m_editSymGraphOnlyBtn->SetLabel(Wx(aItem->symbol_replace_graphics_only
                                               ? "☑ 仅替换标准符号图形（不额外生成重复器件）"
                                               : "☐ 替换标准符号图形并同时生成工程器件"));
    }
    if (m_replaceGuardLbl)
    {
        if (isRepl && m_host)
        {
            const auto val = library::ValidateStandardLibraryReplacement(
                *aItem, aItem->replace_target_id, m_host->GetPartsDatabase());
            m_replaceGuardLbl->SetLabel(Wx((val.ok ? (val.has_warning ? "⚠ " : "✓ ") : "✗ ") + val.message));
            m_replaceGuardLbl->SetForegroundColour(!val.ok ? pal.statusRed
                                                           : (val.has_warning ? pal.statusAmber : pal.statusGreen));
            m_replaceGuardLbl->Wrap(FromDIP(385));
            m_replaceGuardLbl->Show(true);
        }
        else if (!isRepl && !aItem->suggested_standard_target_id.empty())
        {
            m_replaceGuardLbl->SetLabel(
                Wx("提示：点击上方「替换标准库」可直接覆盖标准库目标 " + aItem->suggested_standard_target_id));
            m_replaceGuardLbl->SetForegroundColour(pal.textSecondary);
            m_replaceGuardLbl->Wrap(FromDIP(385));
            m_replaceGuardLbl->Show(true);
        }
        else
        {
            m_replaceGuardLbl->Hide();
        }
    }
    if (m_previewCard) m_previewCard->Layout();
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::openStandardTargetPickerMenu()
{
    if (!m_host || !m_listBox || !m_editStdTargetBtn) return;
    const int sel = m_listBox->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= m_filteredIndices.size()) return;
    const size_t planIdx = m_filteredIndices[static_cast<size_t>(sel)];
    auto&        item    = m_plan.items[planIdx];
    auto&        db      = m_host->GetPartsDatabase();

    auto pickTarget = [this, planIdx, sel](const std::string& targetId) {
        if (planIdx >= m_plan.items.size()) return;
        auto& it = m_plan.items[planIdx];
        it.replace_standard_target = true;
        it.replace_target_id       = targetId;
        it.selected                = true;
        updateStandardReplaceControls(&it);
        updateSummaryBadges();
        if (m_listBox) m_listBox->RefreshRow(sel);
    };

    std::vector<LixteenMenuEntry> menuItems;
    if (!item.suggested_standard_target_id.empty())
    {
        LixteenMenuEntry rec;
        rec.label     = Wx("★ 推荐匹配: " + item.suggested_standard_target_id);
        rec.checkable = true;
        rec.radio     = true;
        rec.checked   = (item.replace_target_id == item.suggested_standard_target_id);
        rec.action    = [pickTarget, tid = item.suggested_standard_target_id]() { pickTarget(tid); };
        menuItems.push_back(std::move(rec));

        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        menuItems.push_back(std::move(sep));
    }

    if (item.kind == library::IngestItemKind::Footprint)
    {
        const auto allFps = db.QueryFootprints({});
        std::map<std::string, std::vector<const library::FootprintRecord*>> byLib;
        for (const auto& f : allFps)
        {
            std::string lib = "LX_FP_User";
            if (const auto c = f.kicad_fpid.find(':'); c != std::string::npos)
                lib = f.kicad_fpid.substr(0, c);
            byLib[lib].push_back(&f);
        }
        for (auto& [lib, vec] : byLib)
        {
            // Put matching pad-count footprints first within each standard library submenu!
            std::stable_sort(vec.begin(), vec.end(), [&](const library::FootprintRecord* a, const library::FootprintRecord* b) {
                const bool am = (item.pin_count > 0 && a->pin_count == item.pin_count);
                const bool bm = (item.pin_count > 0 && b->pin_count == item.pin_count);
                if (am != bm) return am > bm;
                return a->footprint_id < b->footprint_id;
            });
            LixteenMenuEntry sub;
            sub.kind  = LixteenMenuEntry::Kind::Submenu;
            sub.label = Wx(lib + " (" + std::to_string(vec.size()) + ")");
            for (const auto* f : vec)
            {
                const std::string tid = f->kicad_fpid.empty() ? f->footprint_id : f->kicad_fpid;
                LixteenMenuEntry  ce;
                std::string       lbl = f->footprint_id + "  [" + std::to_string(f->pin_count) + "P]";
                if (!f->display_name.empty() && f->display_name != f->footprint_id)
                    lbl += " · " + f->display_name;
                ce.label     = Wx(lbl);
                ce.checkable = true;
                ce.radio     = true;
                ce.checked   = (item.replace_target_id == tid || item.replace_target_id == f->footprint_id);
                ce.action    = [pickTarget, tid]() { pickTarget(tid); };
                sub.children.push_back(std::move(ce));
            }
            menuItems.push_back(std::move(sub));
        }
    }
    else
    {
        const auto allSyms = db.QuerySymbols({});
        std::map<std::string, std::vector<const library::SymbolRecord*>> byLib;
        for (const auto& s : allSyms)
        {
            const std::string lib = s.lib_nick.empty() ? "LX_SYM_User" : s.lib_nick;
            byLib[lib].push_back(&s);
        }
        for (auto& [lib, vec] : byLib)
        {
            std::stable_sort(vec.begin(), vec.end(), [&](const library::SymbolRecord* a, const library::SymbolRecord* b) {
                const bool am = (item.pin_count > 0 && a->pin_count == item.pin_count);
                const bool bm = (item.pin_count > 0 && b->pin_count == item.pin_count);
                if (am != bm) return am > bm;
                return a->symbol_name < b->symbol_name;
            });
            LixteenMenuEntry sub;
            sub.kind  = LixteenMenuEntry::Kind::Submenu;
            sub.label = Wx(lib + " (" + std::to_string(vec.size()) + ")");
            for (const auto* s : vec)
            {
                LixteenMenuEntry ce;
                std::string      lbl = s->symbol_name + "  [" + std::to_string(s->pin_count) + "P]";
                if (!s->display_name.empty() && s->display_name != s->symbol_name)
                    lbl += " · " + s->display_name;
                ce.label     = Wx(lbl);
                ce.checkable = true;
                ce.radio     = true;
                ce.checked   = (item.replace_target_id == s->symbol_id);
                ce.action    = [pickTarget, tid = s->symbol_id]() { pickTarget(tid); };
                sub.children.push_back(std::move(ce));
            }
            menuItems.push_back(std::move(sub));
        }
    }

    ShowLixteenPopupMenu(m_editStdTargetBtn, menuItems, wxPoint(0, m_editStdTargetBtn->GetSize().y + 2));
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::openCategoryPickerMenu()
{
    if (!m_host || !m_listBox || !m_editCatBtn) return;
    const int sel = m_listBox->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= m_filteredIndices.size()) return;
    const size_t planIdx = m_filteredIndices[static_cast<size_t>(sel)];
    if (m_plan.items[planIdx].kind != library::IngestItemKind::SymbolAndPart) return;

    const auto cats = m_host->GetPartsDatabase().ListCategories();
    std::vector<LixteenMenuEntry> items;
    for (const auto& c : cats)
    {
        if (!c.parent_code.empty()) continue;
        LixteenMenuEntry e;
        e.label     = Wx(c.display_name);
        e.checkable = true;
        e.radio     = true;
        e.checked   = (m_plan.items[planIdx].category == c.code);
        e.action    = [this, planIdx, sel, code = c.code]() {
            if (planIdx >= m_plan.items.size()) return;
            m_plan.items[planIdx].category = code;
            if (m_listBox) m_listBox->RefreshRow(sel);
            loadSelectedRowIntoEditor();
        };
        items.push_back(std::move(e));
    }
    ShowLixteenPopupMenu(m_editCatBtn, items, wxPoint(0, m_editCatBtn->GetSize().y + 2));
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::toggleRowSelection(size_t aPlanIndex)
{
    if (aPlanIndex >= m_plan.items.size()) return;
    auto& it    = m_plan.items[aPlanIndex];
    it.selected = !it.selected;
    if (it.status != library::IngestItemStatus::MissingInLibrary)
        it.replace_existing = it.selected;
    if (m_listBox) m_listBox->Refresh();
    updateSummaryBadges();
    loadSelectedRowIntoEditor();
}

void LIXTEEN_PROJECT_LIB_INGEST_DIALOG::onCommitIngest()
{
    if (!m_host) return;
    int selCnt = 0;
    std::vector<std::string> stdReplaceTargets;
    for (const auto& it : m_plan.items)
    {
        if (!it.selected) continue;
        ++selCnt;
        if (it.replace_standard_target)
        {
            const auto val = library::ValidateStandardLibraryReplacement(
                it, it.replace_target_id, m_host->GetPartsDatabase());
            if (!val.ok)
            {
                setStatus(Wx("替换拦截 (" + it.original_name + "): " + val.message), true);
                return;
            }
            stdReplaceTargets.push_back(it.original_name + " → " + val.target_display);
        }
    }
    if (selCnt == 0)
    {
        setStatus(Wx("请至少勾选一项"), true);
        return;
    }

    if (!stdReplaceTargets.empty())
    {
        std::string msg = "即将把以下 " + std::to_string(stdReplaceTargets.size()) +
                          " 项工程符号/封装原位覆盖到标准库（关联器件立即生效，重启后持久保留）：\n";
        const size_t lim = (std::min)(stdReplaceTargets.size(), static_cast<size_t>(8));
        for (size_t i = 0; i < lim; ++i) msg += "• " + stdReplaceTargets[i] + "\n";
        if (stdReplaceTargets.size() > lim)
            msg += "… 等共 " + std::to_string(stdReplaceTargets.size()) + " 项\n";
        msg += "（如需撤回，可随时在「库路径 → 恢复默认内置库」还原）";
        if (!ShowLixteenConfirmDialog(this, m_host, "确认替换标准库", msg, "确认替换", false))
            return;
    }

    for (auto& it : m_plan.items)
    {
        if (!it.selected) continue;
        it.standardized_name = lixteen::util::SanitizeSafeFileStem(
            it.standardized_name, it.original_name.empty() ? "item" : it.original_name);
    }

    const std::filesystem::path userLibRoot = m_host->GetUserLibraryRoot();
    m_commitSummary = library::CommitProjectLibraryIngest(m_plan, m_host->GetPartsDatabase(), userLibRoot);
    if (!m_commitSummary.ok)
    {
        setStatus(Wx("入库失败: " + m_commitSummary.error), true);
        return;
    }

    std::set<std::string> fpLibs(m_commitSummary.touched_fp_libs.begin(), m_commitSummary.touched_fp_libs.end());
    std::set<std::string> symLibs(m_commitSummary.touched_sym_libs.begin(), m_commitSummary.touched_sym_libs.end());
    for (const auto& it : m_plan.items)
    {
        if (!it.selected || it.target_lib_nick.empty()) continue;
        if (it.kind == library::IngestItemKind::Footprint) fpLibs.insert(it.target_lib_nick);
        else symLibs.insert(it.target_lib_nick);
    }
    for (const auto& nick : fpLibs)
    {
        const auto dir = userLibRoot / "footprints" / (nick + ".pretty");
        if (std::filesystem::is_directory(dir))
        {
            m_host->RegisterUserLibraryTableEntry(nick, dir, false);
            m_host->SyncAndBroadcastLibraryMutation(nick, false, false);
        }
    }
    for (const auto& nick : symLibs)
    {
        const auto symFile = userLibRoot / "symbols" / (nick + ".kicad_sym");
        if (std::filesystem::exists(symFile))
        {
            m_host->RegisterUserLibraryTableEntry(nick, symFile, true);
            m_host->SyncAndBroadcastLibraryMutation(nick, true, false);
        }
    }
    m_host->RefreshAllPartsLibraryViews();

    EndModal(wxID_OK);
}

}  // namespace lixteen::wb
