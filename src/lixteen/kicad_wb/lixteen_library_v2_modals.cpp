#include "kicad_wb/lixteen_library_v2_modals.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_parts_preview_widgets.h"
#include "kicad_wb/lixteen_safe_open.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/lcsc_importer.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/library/parts_database.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <json_common.h>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/dirdlg.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <memory>
#include <sstream>
#include <thread>

namespace lixteen::wb
{

namespace
{

using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::util::StripLibPrefix;
using lixteen::util::TrimAscii;
using lixteen::wb::SafeUtf8;
using lixteen::wb::Wx;

std::string SanitizeCategorySlug(std::string_view raw)
{
    std::string out;
    for (unsigned char ch : raw)
    {
        if (std::isalnum(ch) || ch == '_')
            out.push_back(static_cast<char>(std::tolower(ch)));
        else if (ch == '-' || ch == ' ')
            out.push_back('_');
    }
    while (!out.empty() && out.front() == '_') out.erase(out.begin());
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.empty()) out = "custom_cat";
    return out;
}

std::filesystem::path ResolveModDiskPath(LIXTEEN_WORKBENCH_HOST* aHost, const std::string& aFootprintId)
{
    if (!aHost || aFootprintId.empty()) return {};
    const auto& db = aHost->GetPartsDatabase();
    if (const auto* fp = db.FindFootprint(aFootprintId))
    {
        std::error_code ec;
        if (!fp->disk_mod_path.empty() && std::filesystem::is_regular_file(fp->disk_mod_path, ec))
            return fp->disk_mod_path;
        const std::string fpid = fp->kicad_fpid.empty() ? fp->footprint_id : fp->kicad_fpid;
        const std::size_t col  = fpid.find(':');
        if (col != std::string::npos)
        {
            const std::string nick = fpid.substr(0, col);
            const std::string name = fpid.substr(col + 1);
            const auto cand = aHost->GetUserLibraryRoot() / "footprints" / (nick + ".pretty") / (name + ".kicad_mod");
            if (std::filesystem::is_regular_file(cand, ec)) return cand;
        }
    }
    return {};
}

class LrcIssueListBox : public wxVListBox
{
public:
    LrcIssueListBox(wxWindow* aParent, bool aDark, const std::vector<library::LrcIssue>& aIssues)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_dark(aDark)
        , m_issues(aIssues)
    {
        const auto pal = GetMacPalette(aDark);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
        SetItemCount(m_issues.size());
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(36)); }

    void OnDrawBackground(wxDC& dc, const wxRect& r, size_t n) const override
    {
        const auto pal = GetMacPalette(m_dark);
        dc.SetBrush(wxBrush(IsSelected(n) ? pal.accentSoftBg : pal.surfaceBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(r);
        dc.SetPen(wxPen(pal.hairline, 1));
        dc.DrawLine(r.x + FromDIP(8), r.GetBottom(), r.GetRight() - FromDIP(8), r.GetBottom());
    }

    void OnDrawItem(wxDC& dc, const wxRect& r, size_t n) const override
    {
        if (n >= m_issues.size()) return;
        const auto& iss = m_issues[n];
        const auto  pal = GetMacPalette(m_dark);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc) return;

        const wxFont bf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD);
        wxColour fg = pal.textSecondary;
        std::string tag = "信息";
        if (iss.severity == library::LrcSeverity::Error)
        {
            fg  = pal.statusRed;
            tag = "错误";
        }
        else if (iss.severity == library::LrcSeverity::Warning)
        {
            fg  = pal.statusAmber;
            tag = "警告";
        }
        gc->SetFont(bf, fg);
        gc->DrawText(Wx("[" + tag + "]"), r.x + FromDIP(8), r.y + FromDIP(8));

        const wxFont sf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        gc->SetFont(sf, pal.textPrimary);
        gc->Clip(r.x + FromDIP(52), r.y, (std::max)(40, r.width - FromDIP(60)), r.height);
        gc->DrawText(Wx(iss.message), r.x + FromDIP(52), r.y + FromDIP(8));
        gc->ResetClip();
    }

private:
    bool                           m_dark = true;
    std::vector<library::LrcIssue> m_issues;
};

class PinPadTableListBox : public wxVListBox
{
public:
    PinPadTableListBox(wxWindow* aParent,
                       bool aDark,
                       const std::vector<library::PinPadMappingRow>& aRows,
                       std::function<void(const library::PinPadMappingRow&)> aOnSelect)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_dark(aDark)
        , m_rows(aRows)
        , m_onSelect(std::move(aOnSelect))
    {
        const auto pal = GetMacPalette(aDark);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
        SetItemCount(m_rows.size());
        Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
            const int sel = GetSelection();
            if (sel >= 0 && static_cast<size_t>(sel) < m_rows.size() && m_onSelect)
                m_onSelect(m_rows[static_cast<size_t>(sel)]);
        });
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(30)); }

    void OnDrawBackground(wxDC& dc, const wxRect& r, size_t n) const override
    {
        const auto pal = GetMacPalette(m_dark);
        dc.SetBrush(wxBrush(IsSelected(n) ? pal.accentSoftBg : pal.surfaceBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(r);
        dc.SetPen(wxPen(pal.hairline, 1));
        dc.DrawLine(r.x + FromDIP(6), r.GetBottom(), r.GetRight() - FromDIP(6), r.GetBottom());
    }

    void OnDrawItem(wxDC& dc, const wxRect& r, size_t n) const override
    {
        if (n >= m_rows.size()) return;
        const auto& row = m_rows[n];
        const auto  pal = GetMacPalette(m_dark);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc) return;

        const wxFont bf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD);
        const wxFont sf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);

        const int y = r.y + FromDIP(6);
        gc->SetFont(bf, pal.textPrimary);
        gc->DrawText(Wx(row.has_symbol ? (row.pin_number.empty() ? "-" : row.pin_number) : "-"), r.x + FromDIP(10), y);

        gc->SetFont(sf, pal.textPrimary);
        gc->Clip(r.x + FromDIP(58), r.y, FromDIP(126), r.height);
        gc->DrawText(Wx(row.pin_name.empty() ? "~" : row.pin_name), r.x + FromDIP(58), y);
        gc->ResetClip();

        gc->SetFont(bf, pal.accentSoftFg);
        gc->DrawText(Wx(row.has_pad ? row.pin_number : "-"), r.x + FromDIP(192), y);

        char szBuf[48]{};
        if (row.has_pad && row.pad_w_mm > 0.01)
            std::snprintf(szBuf, sizeof(szBuf), "%.2f×%.2fmm", row.pad_w_mm, row.pad_h_mm);
        else
            std::snprintf(szBuf, sizeof(szBuf), "-");
        gc->SetFont(sf, pal.textSecondary);
        gc->DrawText(Wx(szBuf), r.x + FromDIP(242), y);

        wxColour stFg = pal.statusGreen;
        std::string stTxt = "1:1 匹配";
        if (row.status == "pad_short")
        {
            stFg  = pal.statusRed;
            stTxt = "焊盘短路";
        }
        else if (row.status == "missing_pad")
        {
            stFg  = pal.statusRed;
            stTxt = "缺焊盘";
        }
        else if (row.status == "orphan_pad")
        {
            stFg  = pal.statusAmber;
            stTxt = "多余焊盘";
        }
        else if (row.status == "duplicate_pin")
        {
            stFg  = pal.statusRed;
            stTxt = "重号";
        }
        gc->SetFont(bf, stFg);
        gc->DrawText(Wx(stTxt), r.GetRight() - FromDIP(76), y);
    }

private:
    bool                                                   m_dark = true;
    std::vector<library::PinPadMappingRow>                 m_rows;
    std::function<void(const library::PinPadMappingRow&)>  m_onSelect;
};

class NativeLibTableListBox : public wxVListBox
{
public:
    NativeLibTableListBox(wxWindow* aParent, bool aDark)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_dark(aDark)
    {
        const auto pal = GetMacPalette(aDark);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
    }

    void SetEntries(std::vector<LIXTEEN_WORKBENCH_HOST::MountedLibraryTableEntry> aEntries)
    {
        m_entries = std::move(aEntries);
        SetItemCount(m_entries.size());
        if (m_entries.empty()) SetSelection(wxNOT_FOUND);
        else SetSelection(0);
        Refresh(false);
    }

    const LIXTEEN_WORKBENCH_HOST::MountedLibraryTableEntry* SelectedEntry() const
    {
        const int sel = GetSelection();
        if (sel < 0 || static_cast<size_t>(sel) >= m_entries.size()) return nullptr;
        return &m_entries[static_cast<size_t>(sel)];
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(56)); }

    void OnDrawBackground(wxDC& dc, const wxRect& r, size_t n) const override
    {
        const auto pal = GetMacPalette(m_dark);
        dc.SetBrush(wxBrush(IsSelected(n) ? pal.accentSoftBg : pal.surfaceBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(r);
        dc.SetPen(wxPen(pal.hairline, 1));
        dc.DrawLine(r.x + FromDIP(8), r.GetBottom(), r.GetRight() - FromDIP(8), r.GetBottom());
    }

    void OnDrawItem(wxDC& dc, const wxRect& r, size_t n) const override
    {
        if (n >= m_entries.size()) return;
        const auto& e   = m_entries[n];
        const auto  pal = GetMacPalette(m_dark);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc) return;

        const wxFont tagF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);
        const wxColour tagFg = e.is_project_scope ? pal.statusAmber : pal.accentSoftFg;
        gc->SetFont(tagF, tagFg);
        gc->DrawText(Wx(e.is_project_scope ? "[当前工程]" : "[全局库表]"), r.x + FromDIP(8), r.y + FromDIP(6));

        const wxFont nameF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_BOLD);
        gc->SetFont(nameF, pal.textPrimary);
        double nw = 0.0, nh = 0.0;
        gc->GetTextExtent(Wx(e.nickname), &nw, &nh);
        const double y1 = r.y + FromDIP(6);
        gc->Clip(r.x + FromDIP(74), r.y + FromDIP(2), (std::max)(40, r.width - FromDIP(84)), nh + FromDIP(8));
        gc->DrawText(Wx(e.nickname), r.x + FromDIP(74), y1);
        gc->ResetClip();

        const wxFont uriF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        gc->SetFont(uriF, pal.textSecondary);
        const double y2 = y1 + nh + FromDIP(4);
        gc->Clip(r.x + FromDIP(8), y2 - FromDIP(2), (std::max)(40, r.width - FromDIP(18)),
                 (std::max)(16.0, r.GetBottom() - y2 + FromDIP(2)));
        gc->DrawText(Wx(e.uri), r.x + FromDIP(8), y2);
        gc->ResetClip();
    }

private:
    bool                                                          m_dark = true;
    std::vector<LIXTEEN_WORKBENCH_HOST::MountedLibraryTableEntry> m_entries;
};

}  // namespace

bool ShowLibrarySettingsModal(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost)
{
    if (!aHost) return false;
    const bool dark = aHost->IsDarkWorkbenchTheme();
    const auto pal  = GetMacPalette(dark);
    auto&      db   = aHost->GetPartsDatabase();

    wxDialog dlg(aParent, wxID_ANY, Wx("库路径与原生库表管理"), wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(&dlg, dark);

    auto* root = new wxBoxSizer(wxVERTICAL);

    auto* titleLbl = new wxStaticText(&dlg, wxID_ANY, Wx("全局库根目录"));
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    titleLbl->SetBackgroundColour(pal.chromeBg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    root->Add(titleLbl, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(14));

    auto* subLbl = new wxStaticText(
        &dlg, wxID_ANY,
        Wx("符号库 (symbols/)、封装库 (footprints/)、3D 模型 (3dmodels/)、规格书与数据库统一存放在此目录，切换后立即热生效。"));
    LixteenSetWindowFontRole(subLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    subLbl->SetBackgroundColour(pal.chromeBg);
    subLbl->SetForegroundColour(pal.textSecondary);
    root->Add(subLbl, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(8));

    auto* statusLbl = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    LixteenSetWindowFontRole(statusLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    statusLbl->SetBackgroundColour(pal.chromeBg);
    statusLbl->SetForegroundColour(pal.statusAmber);

    bool changed = false;

    auto* card = new MacCardPanel(&dlg, 8);
    card->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* cSz = new wxBoxSizer(wxVERTICAL);

    auto* pathRow = new wxBoxSizer(wxHORIZONTAL);
    auto* pathCtrl = new wxTextCtrl(card, wxID_ANY, Wx(PathToUtf8(aHost->GetUserLibraryRoot())));
    pathCtrl->SetBackgroundColour(pal.surfaceBg);
    pathCtrl->SetForegroundColour(pal.textPrimary);
    pathRow->Add(pathCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(6));

    auto* browseBtn = new MacToolbarButton(card, wxID_ANY, Wx("浏览..."), MacIconId::OpenFolder, MacButtonVariant::Capsule);
    browseBtn->SetMinHeightDip(26);
    browseBtn->SetBackgroundColour(pal.surfaceBg);
    browseBtn->ApplyTheme(dark);
    browseBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        wxDirDialog dd(&dlg, Wx("选择全局库根目录"), pathCtrl->GetValue());
        if (dd.ShowModal() == wxID_OK)
        {
            pathCtrl->SetValue(dd.GetPath());
        }
    });
    pathRow->Add(browseBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(4));

    auto* openBtn = new MacToolbarButton(card, wxID_ANY, Wx("打开目录"), MacIconId::None, MacButtonVariant::Capsule);
    openBtn->SetMinHeightDip(26);
    openBtn->SetBackgroundColour(pal.surfaceBg);
    openBtn->ApplyTheme(dark);
    openBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        const std::string p = TrimAscii(SafeUtf8(pathCtrl->GetValue()));
        std::error_code ec;
        if (!p.empty() && p.rfind("\\\\", 0) != 0 && p.rfind("//", 0) != 0 &&
            std::filesystem::is_directory(PathFromUtf8(p), ec))
        {
            wxLaunchDefaultApplication(Wx(p));
        }
    });
    pathRow->Add(openBtn, 0, wxALIGN_CENTER_VERTICAL);
    cSz->Add(pathRow, 0, wxEXPAND | wxALL, dlg.FromDIP(10));

    auto* optRow = new wxBoxSizer(wxHORIZONTAL);
    bool migrateExisting = true;
    auto* migToggle = new MacToolbarButton(card, wxID_ANY, Wx("✓ 将现有库文件与数据库迁移到新目录"),
                                           MacIconId::None, MacButtonVariant::Capsule);
    migToggle->SetMinHeightDip(26);
    migToggle->SetBackgroundColour(pal.surfaceBg);
    migToggle->ApplyTheme(dark);
    migToggle->SetActive(true);
    migToggle->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        migrateExisting = !migrateExisting;
        migToggle->SetActive(migrateExisting);
        migToggle->SetLabel(Wx(migrateExisting ? "✓ 将现有库文件与数据库迁移到新目录"
                                               : "○ 仅切换目录（不复制旧目录文件）"));
        card->Layout();
    });
    optRow->Add(migToggle, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));
    optRow->AddStretchSpacer(1);

    const int deletedCount = db.DeletedBuiltinCount();
    auto* restoreBtn = new MacToolbarButton(
        card, wxID_ANY,
        Wx(deletedCount > 0 ? ("恢复默认内置库 (" + std::to_string(deletedCount) + " 项已删)")
                            : "恢复默认内置库"),
        MacIconId::Refresh, MacButtonVariant::Capsule);
    restoreBtn->SetMinHeightDip(26);
    restoreBtn->SetBackgroundColour(pal.surfaceBg);
    restoreBtn->ApplyTheme(dark);
    restoreBtn->Bind(wxEVT_BUTTON, [&, restoreBtn](wxCommandEvent&) {
        int restored = 0;
        std::string err;
        if (db.RestoreAllDeletedBuiltins(aHost->GetUserLibraryRoot(), &restored, &err))
        {
            aHost->SyncAndBroadcastLibraryMutation({}, true, false);
            aHost->SyncAndBroadcastLibraryMutation({}, false, true);
            changed = true;
            restoreBtn->SetLabel(Wx("恢复默认内置库"));
            statusLbl->SetForegroundColour(pal.statusGreen);
            statusLbl->SetLabel(Wx(restored > 0 ? ("已恢复 " + std::to_string(restored) + " 项已删除的默认内置库并同步磁盘文件")
                                                : "当前默认内置库均完整，无需恢复"));
            card->Layout();
        }
        else
        {
            statusLbl->SetForegroundColour(pal.statusRed);
            statusLbl->SetLabel(Wx("恢复默认内置库失败: " + err));
        }
    });
    optRow->Add(restoreBtn, 0, wxALIGN_CENTER_VERTICAL);
    cSz->Add(optRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(10));

    card->SetSizer(cSz);
    root->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(10));

    // Native KiCad Library Table Management Card (cleanup leftover JM039A / project / global tables!)
    auto* tblCard = new MacCardPanel(&dlg, 8);
    tblCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* tSz = new wxBoxSizer(wxVERTICAL);

    auto* tHdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* tHdrLbl = new wxStaticText(tblCard, wxID_ANY, Wx("原生库表管理（可移除多余的历史工程/全局符号与封装库）"));
    wxFont hf = tHdrLbl->GetFont();
    hf.SetWeight(wxFONTWEIGHT_BOLD);
    tHdrLbl->SetFont(hf);
    tHdrLbl->SetBackgroundColour(pal.surfaceBg);
    tHdrLbl->SetForegroundColour(pal.textPrimary);
    tHdrRow->Add(tHdrLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    bool showingSymTable = true;
    auto* tblList = new NativeLibTableListBox(tblCard, dark);
    tblList->SetMinSize(wxSize(-1, dlg.FromDIP(180)));

    auto reloadTableList = [&]() {
        tblList->SetEntries(aHost->ListMountedLibraryTableEntries(showingSymTable));
    };

    auto* tblSeg = new MacSegmentedControl(
        tblCard, wxID_ANY,
        std::vector<MacSegmentedControl::SegmentItem>{
            {MacIconId::None, Wx("符号库表"), Wx("管理 sym-lib-table 中的符号库")},
            {MacIconId::None, Wx("封装库表"), Wx("管理 fp-lib-table 中的封装库")},
        });
    tblSeg->SetSegmentMetricsDip(72, 24);
    tblSeg->SetBackgroundColour(pal.surfaceBg);
    tblSeg->ApplyTheme(dark);
    tblSeg->SetOnChanged([&](int idx) {
        showingSymTable = (idx == 0);
        reloadTableList();
    });
    tHdrRow->Add(tblSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(6));

    auto* rmLibBtn = new MacToolbarButton(tblCard, wxID_ANY, Wx("移除选中库"),
                                          MacIconId::None, MacButtonVariant::TintedAccent);
    rmLibBtn->SetMinHeightDip(24);
    rmLibBtn->SetSemanticTint(MacSemanticTint::Red);
    rmLibBtn->SetBackgroundColour(pal.surfaceBg);
    rmLibBtn->ApplyTheme(dark);
    rmLibBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        const auto* sel = tblList->SelectedEntry();
        if (!sel)
        {
            statusLbl->SetForegroundColour(pal.statusAmber);
            statusLbl->SetLabel(Wx("请先在列表中选中一个原生库"));
            return;
        }
        std::string err;
        const std::string nick = sel->nickname;
        const bool isProj = sel->is_project_scope;
        if (aHost->RemoveLibraryTableEntry(nick, showingSymTable, isProj, &err))
        {
            changed = true;
            reloadTableList();
            statusLbl->SetForegroundColour(pal.statusGreen);
            statusLbl->SetLabel(Wx("已从" + std::string(isProj ? "工程" : "全局") +
                                   (showingSymTable ? "符号库表" : "封装库表") + "移除: " + nick));
        }
        else
        {
            statusLbl->SetForegroundColour(pal.statusRed);
            statusLbl->SetLabel(Wx("移除失败: " + err));
        }
    });
    tHdrRow->Add(rmLibBtn, 0, wxALIGN_CENTER_VERTICAL);

    tSz->Add(tHdrRow, 0, wxEXPAND | wxALL, dlg.FromDIP(10));
    tSz->Add(tblList, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(8));
    tblCard->SetSizer(tSz);
    root->Add(tblCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(10));

    reloadTableList();

    root->Add(statusLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(8));

    auto* foot = new wxBoxSizer(wxHORIZONTAL);
    foot->AddStretchSpacer(1);
    auto* cancelBtn = new MacToolbarButton(&dlg, wxID_CANCEL, Wx("关闭"), MacIconId::None, MacButtonVariant::Capsule);
    cancelBtn->SetMinHeightDip(28);
    cancelBtn->SetBackgroundColour(pal.chromeBg);
    cancelBtn->ApplyTheme(dark);
    cancelBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(changed ? wxID_OK : wxID_CANCEL); });
    foot->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(6));

    auto* applyBtn = new MacToolbarButton(&dlg, wxID_OK, Wx("应用路径并切换"), MacIconId::Save, MacButtonVariant::PrimaryAccent);
    applyBtn->SetMinHeightDip(28);
    applyBtn->SetBackgroundColour(pal.chromeBg);
    applyBtn->ApplyTheme(dark);
    applyBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        const std::string newStr = TrimAscii(SafeUtf8(pathCtrl->GetValue()));
        if (newStr.empty())
        {
            statusLbl->SetForegroundColour(pal.statusRed);
            statusLbl->SetLabel(Wx("路径不能为空"));
            return;
        }
        const std::filesystem::path newRoot = PathFromUtf8(newStr);
        if (newRoot == aHost->GetUserLibraryRoot())
        {
            dlg.EndModal(wxID_OK);
            return;
        }
        std::string err;
        if (!aHost->SetUserLibraryRoot(newRoot, migrateExisting, &err))
        {
            statusLbl->SetForegroundColour(pal.statusRed);
            statusLbl->SetLabel(Wx("切换失败: " + err));
            return;
        }
        changed = true;
        dlg.EndModal(wxID_OK);
    });
    foot->Add(applyBtn, 0);
    root->Add(foot, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(12));

    dlg.SetSizer(root);
    FitAndClampDialogToDisplay(&dlg, wxSize(760, 520), wxSize(600, 420));
    dlg.ShowModal();
    return changed;
}

bool ShowLrcVerifyAndSignOffModal(wxWindow*                    aParent,
                                  LIXTEEN_WORKBENCH_HOST*      aHost,
                                  const LrcVerifyModalRequest& aReq)
{
    if (!aHost) return false;
    const bool dark = aHost->IsDarkWorkbenchTheme();
    const auto pal  = GetMacPalette(dark);
    auto&      db   = aHost->GetPartsDatabase();

    const std::string symPathStr = aReq.symbol_id.empty() ? std::string() : aHost->ResolveGlobalSymbolLibPath(aReq.symbol_id);
    const std::filesystem::path symLibPath = symPathStr.empty() ? std::filesystem::path() : PathFromUtf8(symPathStr);
    const std::string           symName    = StripLibPrefix(aReq.symbol_id);
    const std::filesystem::path modPath    = ResolveModDiskPath(aHost, aReq.footprint_id);

    const auto* fpRec   = aReq.footprint_id.empty() ? nullptr : db.FindFootprint(aReq.footprint_id);
    const auto* partRec = aReq.part_id.empty() ? nullptr : db.FindPart(aReq.part_id);
    std::filesystem::path model3dPath;
    if (fpRec && !fpRec->model_3d_path.empty()) model3dPath = fpRec->model_3d_path;

    auto report = library::AuditLibraryFilesLrc(
        symLibPath, symName, modPath, aReq.category, model3dPath, aReq.source_kind);

    if (!aReq.part_id.empty() && (aReq.footprint_id.empty() || modPath.empty()))
    {
        report.issues.push_back({
            "MISSING_FOOTPRINT",
            library::LrcSeverity::Error,
            aReq.footprint_id.empty()
                ? "该器件尚未绑定 PCB 封装，严禁签核为「已校」！"
                : ("找不到本地 .kicad_mod 封装文件 (" + aReq.footprint_id + ")，严禁签核为「已校」！"),
            ""
        });
        ++report.error_count;
        report.passed = false;
        report.recommended_verify_status = "error";
        report.summary = "LRC 发现 " + std::to_string(report.error_count) + " 错误 / " +
                         std::to_string(report.warning_count) + " 警告";
    }

    bool mutated = false;
    // Immediately revoke any stale "verified" status in DB whenever real LRC finds an Error!
    if (report.error_count > 0)
    {
        if (!aReq.part_id.empty() && (!partRec || partRec->verify_status != "error"))
        {
            (void)db.SetPartVerifyStatus(aReq.part_id, "error", report.summary);
            mutated = true;
        }
        if (!aReq.footprint_id.empty() && (!fpRec || fpRec->verify_status != "error"))
        {
            (void)db.SetFootprintVerifyStatus(aReq.footprint_id, "error", report.summary);
            mutated = true;
        }
    }

    auto alive = std::make_shared<UiAliveState>();
    std::thread onlineWorker;
    struct WorkerGuard
    {
        std::shared_ptr<UiAliveState>& st;
        std::thread&                   th;
        ~WorkerGuard()
        {
            if (st) st->RequestClose();
            if (th.joinable()) th.join();
        }
    } workerGuard{alive, onlineWorker};

    wxDialog dlg(aParent, wxID_ANY,
                 Wx("LRC 核查与焊盘对照" + (aReq.title.empty() ? std::string() : (" · " + aReq.title))),
                 wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxCLIP_CHILDREN);
    dlg.SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(&dlg, dark);
    dlg.Bind(wxEVT_CLOSE_WINDOW, [alive](wxCloseEvent& ev) {
        if (alive) alive->RequestClose();
        ev.Skip();
    });

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Top summary strip
    {
        auto* topRow = new wxBoxSizer(wxHORIZONTAL);
        const MacBadgeTone tone = (report.error_count > 0) ? MacBadgeTone::Danger
                                : (report.warning_count > 0) ? MacBadgeTone::Warning
                                                             : MacBadgeTone::Success;
        auto* badge = new MacStatusBadge(&dlg, Wx(report.passed ? "LRC 通过" : "LRC 发现异常"), tone, true);
        badge->SetBackgroundColour(pal.chromeBg);
        badge->ApplyTheme(dark);
        topRow->Add(badge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

        std::string sumTxt = report.summary;
        if (report.dimensions.valid)
        {
            char dbuf[128]{};
            std::snprintf(dbuf, sizeof(dbuf), "  |  跨距 %.2f×%.2fmm · 间距 %.2fmm · 最小净距 %.2fmm",
                          report.dimensions.span_x_mm, report.dimensions.span_y_mm,
                          report.dimensions.pitch_mm, report.dimensions.min_clearance_mm);
            sumTxt += dbuf;
        }
        auto* sumLbl = new wxStaticText(&dlg, wxID_ANY, Wx(sumTxt),
                                        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        sumLbl->SetBackgroundColour(pal.chromeBg);
        sumLbl->SetForegroundColour(pal.textPrimary);
        topRow->Add(sumLbl, 1, wxALIGN_CENTER_VERTICAL);
        root->Add(topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(10));
    }

    // Visual previews side by side (with auto-dimension ruler enabled by default!)
    PartSymbolPreviewCanvas* symCanvas = nullptr;
    FootprintPreviewCanvas*  fpCanvas  = nullptr;
    {
        auto* prevRow = new wxBoxSizer(wxHORIZONTAL);
        symCanvas = new PartSymbolPreviewCanvas(&dlg, 220, dark, false);
        if (partRec) symCanvas->SetPartSymbol(partRec, 1, symPathStr);
        else if (!aReq.symbol_id.empty()) symCanvas->SetSymbolById(aReq.symbol_id, symName, 1, symPathStr);
        prevRow->Add(symCanvas, 1, wxEXPAND | wxRIGHT, dlg.FromDIP(8));

        fpCanvas = new FootprintPreviewCanvas(&dlg, 220, dark, false);
        if (fpRec)
        {
            fpCanvas->SetData(fpRec, db.GetFootprintPreview(fpRec->footprint_id));
            fpCanvas->SetShowDimensions(true);
        }
        else
        {
            fpCanvas->SetData(nullptr, db.GetFootprintPreview(""));
        }
        prevRow->Add(fpCanvas, 1, wxEXPAND);
        root->Add(prevRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(10));
    }

    // Middle split: Left = 6-rule Issues, Right = Interactive Pin<->Pad Table
    {
        auto* midRow = new wxBoxSizer(wxHORIZONTAL);

        auto* issCard = new MacCardPanel(&dlg, 8);
        issCard->SetCardColours(pal.surfaceBg, pal.hairline);
        auto* iSz = new wxBoxSizer(wxVERTICAL);
        auto* iHdr = new wxStaticText(issCard, wxID_ANY,
                                      Wx("规则核查 (" + std::to_string(report.issues.size()) + " 条)"));
        wxFont hf = iHdr->GetFont();
        hf.SetWeight(wxFONTWEIGHT_BOLD);
        iHdr->SetFont(hf);
        iHdr->SetBackgroundColour(pal.surfaceBg);
        iHdr->SetForegroundColour(pal.textPrimary);
        iSz->Add(iHdr, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(8));

        if (report.issues.empty())
        {
            auto* okLbl = new wxStaticText(issCard, wxID_ANY, Wx("✓ 全部确定性 LRC 规则均通过，无短路、无缺焊盘、无引脚错配。"));
            okLbl->SetBackgroundColour(pal.surfaceBg);
            okLbl->SetForegroundColour(pal.statusGreen);
            iSz->Add(okLbl, 1, wxEXPAND | wxALL, dlg.FromDIP(12));
        }
        else
        {
            auto* issList = new LrcIssueListBox(issCard, dark, report.issues);
            iSz->Add(issList, 1, wxEXPAND | wxALL, dlg.FromDIP(2));
        }
        issCard->SetSizer(iSz);
        midRow->Add(issCard, 1, wxEXPAND | wxRIGHT, dlg.FromDIP(8));

        auto* ppCard = new MacCardPanel(&dlg, 8);
        ppCard->SetCardColours(pal.surfaceBg, pal.hairline);
        auto* pSz = new wxBoxSizer(wxVERTICAL);
        auto* pHdr = new wxStaticText(
            ppCard, wxID_ANY,
            Wx("引脚 ↔ 焊盘 1:1 核查 (" + std::to_string(report.pin_pad_table.size()) + " 项 · 点击行高亮定位)"));
        pHdr->SetFont(hf);
        pHdr->SetBackgroundColour(pal.surfaceBg);
        pHdr->SetForegroundColour(pal.textPrimary);
        pSz->Add(pHdr, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(8));

        auto* ppList = new PinPadTableListBox(
            ppCard, dark, report.pin_pad_table,
            [symCanvas, fpCanvas](const library::PinPadMappingRow& row) {
                if (symCanvas) symCanvas->SetHighlightedPinNumber(row.has_symbol ? row.pin_number : std::string());
                if (fpCanvas) fpCanvas->SetHighlightedPadNumber(row.has_pad ? row.pin_number : std::string());
            });
        pSz->Add(ppList, 1, wxEXPAND | wxALL, dlg.FromDIP(2));
        ppCard->SetSizer(pSz);
        midRow->Add(ppCard, 1, wxEXPAND);

        root->Add(midRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(8));
    }

    // Live Online LCSC Verification Banner (Verified Safe Read-Only HTTPS Lookup!)
    // Engineering Note: Online LCSC verification queries official public read-only catalog APIs
    // (`wmsc.lcsc.com` / `jlcpcb.com`) via WinHTTP TLS to cross-check C-code existence, MPN,
    // manufacturer, package, and PDF datasheet URL against the local library record. Explicitly
    // required by hardware engineering QA to prevent wrong C-codes or mismatched packages.
    wxStaticText* onlineStatusLbl = nullptr;
    MacToolbarButton* onlineVerifyBtn = nullptr;
    MacToolbarButton* onlineSyncBtn   = nullptr;
    std::optional<library::LcscSearchItem> lastVerifiedHit;
    if (partRec)
    {
        auto* netCard = new MacCardPanel(&dlg, 8);
        netCard->SetCardColours(pal.surfaceBg, pal.hairline);
        auto* nRow = new wxBoxSizer(wxHORIZONTAL);

        onlineStatusLbl = new wxStaticText(
            netCard, wxID_ANY,
            Wx(!partRec->lcsc_part.empty()
                   ? ("立创联网核验：点击右侧「联网核验」实时比对 " + partRec->lcsc_part + " 的官方型号、品牌、封装与规格书")
                   : ("该器件暂无立创编号，点击「联网核验」可按型号 " + partRec->mpn + " 联网查证")),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(onlineStatusLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        onlineStatusLbl->SetBackgroundColour(pal.surfaceBg);
        onlineStatusLbl->SetForegroundColour(pal.textSecondary);
        nRow->Add(onlineStatusLbl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, dlg.FromDIP(10));

        onlineSyncBtn = new MacToolbarButton(netCard, wxID_ANY, Wx("同步立创权威参数"),
                                             MacIconId::SyncEco, MacButtonVariant::TintedAccent);
        onlineSyncBtn->SetMinHeightDip(24);
        onlineSyncBtn->SetBackgroundColour(pal.surfaceBg);
        onlineSyncBtn->ApplyTheme(dark);
        onlineSyncBtn->Hide();
        onlineSyncBtn->Bind(wxEVT_BUTTON, [&, onlineStatusLbl, onlineSyncBtn](wxCommandEvent&) {
            const auto* curPart = db.FindPart(aReq.part_id);
            if (!lastVerifiedHit || !curPart) return;
            auto updated = *curPart;
            if (!lastVerifiedHit->lcsc_part.empty()) updated.lcsc_part = lastVerifiedHit->lcsc_part;
            if (!lastVerifiedHit->mpn.empty()) updated.mpn = lastVerifiedHit->mpn;
            if (!lastVerifiedHit->manufacturer.empty()) updated.manufacturer = lastVerifiedHit->manufacturer;
            if (!lastVerifiedHit->package_raw.empty()) updated.package_code = lastVerifiedHit->package_raw;
            if (!lastVerifiedHit->jlcpcb_class.empty()) updated.jlcpcb_class = lastVerifiedHit->jlcpcb_class;
            if (lastVerifiedHit->stock >= 0) updated.lcsc_stock = lastVerifiedHit->stock;
            if (lastVerifiedHit->unit_price_cny > 0.0) updated.lcsc_price_cny = lastVerifiedHit->unit_price_cny;
            if (!lastVerifiedHit->datasheet_url.empty()) updated.datasheet_url = lastVerifiedHit->datasheet_url;
            if (!updated.lcsc_part.empty()) updated.purchase_url = "https://so.szlcsc.com/global.html?k=" + updated.lcsc_part;
            std::string err;
            if (db.UpsertCustomPart(updated, &err))
            {
                mutated = true;
                onlineSyncBtn->Hide();
                onlineStatusLbl->SetForegroundColour(pal.statusGreen);
                onlineStatusLbl->SetLabel(Wx("✓ 已按立创官方数据同步型号、品牌、封装与规格书链接"));
                netCard->Layout();
            }
            else
            {
                onlineStatusLbl->SetForegroundColour(pal.statusRed);
                onlineStatusLbl->SetLabel(Wx("同步失败: " + err));
            }
        });
        nRow->Add(onlineSyncBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(6));

        onlineVerifyBtn = new MacToolbarButton(netCard, wxID_ANY, Wx("联网核验"),
                                               MacIconId::Refresh, MacButtonVariant::Capsule);
        onlineVerifyBtn->SetMinHeightDip(24);
        onlineVerifyBtn->SetBackgroundColour(pal.surfaceBg);
        onlineVerifyBtn->ApplyTheme(dark);
        onlineVerifyBtn->Bind(wxEVT_BUTTON, [&, netCard, onlineStatusLbl, onlineVerifyBtn, onlineSyncBtn](wxCommandEvent&) {
            const auto* curPart = db.FindPart(aReq.part_id);
            if (!curPart) return;
            const std::string queryCode = TrimAscii(curPart->lcsc_part);
            const std::string queryKey  = !queryCode.empty() ? queryCode : TrimAscii(curPart->mpn);
            if (queryKey.empty())
            {
                onlineStatusLbl->SetForegroundColour(pal.statusAmber);
                onlineStatusLbl->SetLabel(Wx("该器件未填写立创编号和型号，无法联网核验"));
                return;
            }
            if (onlineWorker.joinable()) onlineWorker.join();
            onlineVerifyBtn->Enable(false);
            onlineSyncBtn->Hide();
            onlineStatusLbl->SetForegroundColour(pal.accentSoftFg);
            onlineStatusLbl->SetLabel(Wx("正在联网查询立创官方目录: " + queryKey + "..."));
            netCard->Layout();

            const library::PartRecord snap = *curPart;
            onlineWorker = std::thread([&dlg, alive, snap, queryCode, queryKey, pal, netCard,
                                        onlineStatusLbl, onlineVerifyBtn, onlineSyncBtn, &lastVerifiedHit]() {
                std::string searchErr;
                const auto hits = library::SearchLcscCatalog(queryKey, &searchErr);
                std::optional<library::LcscSearchItem> matched;
                if (!queryCode.empty())
                {
                    const std::string wantUp = lixteen::util::ToUpperAscii(queryCode);
                    for (const auto& h : hits)
                    {
                        if (lixteen::util::ToUpperAscii(h.lcsc_part) == wantUp)
                        {
                            matched = h;
                            break;
                        }
                    }
                }
                else if (!hits.empty())
                {
                    matched = hits.front();
                }

                // Also cross-check authoritative detail endpoint for datasheet & stock
                if (matched && !matched->lcsc_part.empty())
                {
                    int qStock = -1;
                    double qPrice = 0.0;
                    std::string qTiers, qDs, qImg, qErr;
                    if (library::FetchLcscMarketQuote(matched->lcsc_part, qStock, qPrice, qTiers, qDs, qImg, &qErr))
                    {
                        if (qStock >= 0) matched->stock = qStock;
                        if (qPrice > 0.0) matched->unit_price_cny = qPrice;
                        if (!qDs.empty()) matched->datasheet_url = qDs;
                    }
                }

                if (alive->IsCancelled()) return;
                PostToUiIfAlive(alive, &dlg, [snap, queryCode, matched, searchErr, pal, netCard,
                                              onlineStatusLbl, onlineVerifyBtn, onlineSyncBtn, &lastVerifiedHit](wxDialog*) {
                    onlineVerifyBtn->Enable(true);
                    if (!matched)
                    {
                        lastVerifiedHit.reset();
                        onlineStatusLbl->SetForegroundColour(pal.statusRed);
                        onlineStatusLbl->SetLabel(Wx(
                            !searchErr.empty()
                                ? ("联网核验失败: " + searchErr)
                                : ("✗ 立创官方目录查无此物料 (" + (queryCode.empty() ? snap.mpn : queryCode) + ")，疑似编号错误或已下架！")));
                        netCard->Layout();
                        return;
                    }

                    lastVerifiedHit = *matched;
                    auto normCmp = [](std::string_view sv) {
                        std::string out;
                        for (unsigned char c : sv)
                            if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
                        return out;
                    };

                    std::vector<std::string> diffs;
                    const std::string locMpn = normCmp(snap.mpn);
                    const std::string netMpn = normCmp(matched->mpn);
                    if (!locMpn.empty() && !netMpn.empty() &&
                        locMpn.find(netMpn) == std::string::npos && netMpn.find(locMpn) == std::string::npos)
                    {
                        diffs.push_back("型号不符(本地:" + snap.mpn + " ≠ 立创:" + matched->mpn + ")");
                    }
                    const std::string locPkg = normCmp(library::NormalizeBomBasePackage(snap.package_code, true));
                    const std::string netPkg = normCmp(library::NormalizeBomBasePackage(matched->package_raw, true));
                    if (!locPkg.empty() && !netPkg.empty() &&
                        locPkg.find(netPkg) == std::string::npos && netPkg.find(locPkg) == std::string::npos)
                    {
                        diffs.push_back("封装差异(本地:" + snap.package_code + " ≠ 立创:" + matched->package_raw + ")");
                    }
                    if (!matched->datasheet_url.empty() && snap.datasheet_url.empty())
                    {
                        diffs.push_back("可补全官方规格书PDF");
                    }

                    if (diffs.empty())
                    {
                        onlineStatusLbl->SetForegroundColour(pal.statusGreen);
                        onlineStatusLbl->SetLabel(Wx("✓ 立创官方核验一致：" + matched->lcsc_part + " · " +
                                                     matched->manufacturer + " · " + matched->mpn + " · " +
                                                     matched->package_raw +
                                                     (matched->stock >= 0 ? (" · 库存 " + std::to_string(matched->stock)) : "")));
                        onlineSyncBtn->Hide();
                    }
                    else
                    {
                        std::string msg = "⚠ 核验发现差异：";
                        for (size_t i = 0; i < diffs.size(); ++i)
                        {
                            if (i > 0) msg += "；";
                            msg += diffs[i];
                        }
                        onlineStatusLbl->SetForegroundColour(pal.statusAmber);
                        onlineStatusLbl->SetLabel(Wx(msg));
                        onlineSyncBtn->Show();
                    }
                    netCard->Layout();
                });
            });
        });
        nRow->Add(onlineVerifyBtn, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM | wxRIGHT, dlg.FromDIP(6));
        netCard->SetSizer(nRow);
        root->Add(netCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(8));
    }

    // Footer actions
    {
        auto* foot = new wxBoxSizer(wxHORIZONTAL);
        auto* tipLbl = new wxStaticText(
            &dlg, wxID_ANY,
            Wx(report.error_count > 0
                   ? "存在阻塞性 LRC 错误，已禁止签核。请先修正焊盘间距/封装绑定后再复核。"
                   : "提示：点击右侧任意引脚行，上方符号与封装视图将同步高亮对应引脚与焊盘。"));
        LixteenSetWindowFontRole(tipLbl, LIXTEEN_FONT_ROLE::CAPTION);
        tipLbl->SetBackgroundColour(pal.chromeBg);
        tipLbl->SetForegroundColour(report.error_count > 0 ? pal.statusRed : pal.textSecondary);
        foot->Add(tipLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

        auto* closeBtn = new MacToolbarButton(&dlg, wxID_CANCEL, Wx("关闭"), MacIconId::None, MacButtonVariant::Capsule);
        closeBtn->SetMinHeightDip(28);
        closeBtn->SetBackgroundColour(pal.chromeBg);
        closeBtn->ApplyTheme(dark);
        closeBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
        foot->Add(closeBtn, 0, wxRIGHT, dlg.FromDIP(6));

        const bool blockSignOff = (report.error_count > 0);
        auto* signBtn = new MacToolbarButton(
            &dlg, wxID_OK,
            Wx(blockSignOff ? "存在 LRC 错误，不可签核" : "标记已校验 ✓"),
            blockSignOff ? MacIconId::None : MacIconId::Save,
            blockSignOff ? MacButtonVariant::TintedAccent : MacButtonVariant::PrimaryAccent);
        signBtn->SetMinHeightDip(28);
        if (blockSignOff)
        {
            signBtn->SetSemanticTint(MacSemanticTint::Red);
            signBtn->Enable(false);
        }
        signBtn->SetBackgroundColour(pal.chromeBg);
        signBtn->ApplyTheme(dark);
        signBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
            if (report.error_count > 0) return;
            const std::string note = report.summary.empty() ? "人工核查签核通过" : report.summary;
            if (!aReq.part_id.empty()) (void)db.SetPartVerifyStatus(aReq.part_id, "verified", note);
            if (!aReq.symbol_id.empty()) (void)db.SetSymbolVerifyStatus(aReq.symbol_id, "verified", note);
            if (!aReq.footprint_id.empty()) (void)db.SetFootprintVerifyStatus(aReq.footprint_id, "verified", note);
            mutated = true;
            dlg.EndModal(wxID_OK);
        });
        foot->Add(signBtn, 0);

        root->Add(foot, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(12));
    }

    dlg.SetSizer(root);
    FitAndClampDialogToDisplay(&dlg, wxSize(980, 720), wxSize(800, 580));
    dlg.ShowModal();
    return mutated;
}

bool ShowCategoryEditorModal(wxWindow*               aParent,
                             LIXTEEN_WORKBENCH_HOST* aHost,
                             const std::string&      aEditCode,
                             const std::string&      aDefaultParentCode)
{
    if (!aHost) return false;
    const bool dark = aHost->IsDarkWorkbenchTheme();
    const auto pal  = GetMacPalette(dark);
    auto&      db   = aHost->GetPartsDatabase();

    std::optional<library::PartCategoryRecord> existing;
    if (!aEditCode.empty()) existing = db.FindCategory(aEditCode);

    wxDialog dlg(aParent, wxID_ANY, Wx(existing ? "编辑分类" : "新建分类"),
                 wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(&dlg, dark);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* card = new MacCardPanel(&dlg, 8);
    card->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* grid = new wxFlexGridSizer(2, dlg.FromDIP(8), dlg.FromDIP(10));
    grid->AddGrowableCol(1, 1);

    auto addRow = [&](const char* lbl, const std::string& defVal, bool readOnly = false) -> wxTextCtrl* {
        auto* l = new wxStaticText(card, wxID_ANY, Wx(lbl));
        l->SetBackgroundColour(pal.surfaceBg);
        l->SetForegroundColour(pal.textPrimary);
        grid->Add(l, 0, wxALIGN_CENTER_VERTICAL);
        auto* t = new wxTextCtrl(card, wxID_ANY, Wx(defVal), wxDefaultPosition, wxDefaultSize,
                                 readOnly ? wxTE_READONLY : 0);
        t->SetBackgroundColour(pal.surfaceBg);
        t->SetForegroundColour(pal.textPrimary);
        grid->Add(t, 1, wxEXPAND);
        return t;
    };

    // Parent selector button (zero legacy wxChoice!)
    std::string chosenParent = existing ? existing->parent_code : aDefaultParentCode;
    const auto  allCats      = db.ListCategories();
    auto parentDisplay = [&](const std::string& code) -> std::string {
        if (code.empty()) return "顶级大类 (无父级)";
        for (const auto& c : allCats)
            if (c.code == code) return c.display_name + " (" + c.code + ")";
        return code;
    };

    {
        auto* l = new wxStaticText(card, wxID_ANY, Wx("所属上级"));
        l->SetBackgroundColour(pal.surfaceBg);
        l->SetForegroundColour(pal.textPrimary);
        grid->Add(l, 0, wxALIGN_CENTER_VERTICAL);

        auto* pBtn = new MacToolbarButton(card, wxID_ANY, Wx(parentDisplay(chosenParent)),
                                          MacIconId::None, MacButtonVariant::Capsule);
        pBtn->SetHasDropdown(true);
        pBtn->SetMinHeightDip(26);
        pBtn->SetBackgroundColour(pal.surfaceBg);
        pBtn->ApplyTheme(dark);
        pBtn->Enable(!existing.has_value());
        pBtn->Bind(wxEVT_BUTTON, [&, pBtn](wxCommandEvent&) {
            std::vector<LixteenMenuEntry> items;
            auto addChoice = [&](const std::string& code, const std::string& label) {
                LixteenMenuEntry e;
                e.label     = Wx(label);
                e.checkable = true;
                e.radio     = true;
                e.checked   = (chosenParent == code);
                e.action    = [&, pBtn, code]() {
                    chosenParent = code;
                    pBtn->SetLabel(Wx(parentDisplay(chosenParent)));
                    card->Layout();
                };
                items.push_back(std::move(e));
            };
            addChoice("", "顶级大类 (无父级)");
            for (const auto& c : allCats)
            {
                if (c.parent_code.empty())
                {
                    addChoice(c.code, c.display_name + " (" + c.code + ")");
                }
            }
            ShowLixteenPopupMenu(pBtn, items, wxPoint(0, pBtn->GetSize().y + 2));
        });
        grid->Add(pBtn, 1, wxEXPAND);
    }

    auto* nameCtrl = addRow("分类名称", existing ? existing->display_name : std::string());
    nameCtrl->SetHint(Wx("例如：激光雷达 / 红外探测器 / FPGA"));

    auto* codeCtrl = addRow("分类标识", existing ? existing->code : std::string(), existing.has_value());
    codeCtrl->SetHint(Wx("留空将自动生成英文标识，如 sensor/lidar"));

    // Format facet keys nicely as comma-separated list for editing
    std::string defaultFacets = "package, height_mm";
    if (existing && !existing->facet_keys_json.empty())
    {
        try
        {
            const auto j = nlohmann::json::parse(existing->facet_keys_json);
            if (j.is_array())
            {
                defaultFacets.clear();
                for (const auto& x : j)
                {
                    if (!x.is_string()) continue;
                    if (!defaultFacets.empty()) defaultFacets += ", ";
                    defaultFacets += x.get<std::string>();
                }
            }
        }
        catch (...) {}
    }
    auto* facetsCtrl = addRow("筛选字段", defaultFacets);
    facetsCtrl->SetHint(Wx("逗号分隔，如: package, 波长, 视场角, height_mm"));

    auto* cWrap = new wxBoxSizer(wxVERTICAL);
    cWrap->Add(grid, 0, wxEXPAND | wxALL, dlg.FromDIP(12));
    card->SetSizer(cWrap);
    root->Add(card, 1, wxEXPAND | wxALL, dlg.FromDIP(14));

    auto* errLbl = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    errLbl->SetBackgroundColour(pal.chromeBg);
    errLbl->SetForegroundColour(pal.statusAmber);
    root->Add(errLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(10));

    bool saved = false;
    auto* foot = new wxBoxSizer(wxHORIZONTAL);
    foot->AddStretchSpacer(1);
    auto* cancelBtn = new MacToolbarButton(&dlg, wxID_CANCEL, Wx("取消"), MacIconId::None, MacButtonVariant::Capsule);
    cancelBtn->SetMinHeightDip(28);
    cancelBtn->SetBackgroundColour(pal.chromeBg);
    cancelBtn->ApplyTheme(dark);
    cancelBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    foot->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(6));

    auto* okBtn = new MacToolbarButton(&dlg, wxID_OK, Wx("保存分类"), MacIconId::Save, MacButtonVariant::PrimaryAccent);
    okBtn->SetMinHeightDip(28);
    okBtn->SetBackgroundColour(pal.chromeBg);
    okBtn->ApplyTheme(dark);
    okBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        const std::string disp = TrimAscii(SafeUtf8(nameCtrl->GetValue()));
        if (disp.empty())
        {
            errLbl->SetLabel(Wx("请输入分类名称"));
            return;
        }
        std::string code = TrimAscii(SafeUtf8(codeCtrl->GetValue()));
        if (code.empty())
        {
            const std::string slug = SanitizeCategorySlug(disp);
            code = chosenParent.empty() ? ("custom_" + slug) : (chosenParent + "/" + slug);
        }
        else if (!chosenParent.empty() && code.find('/') == std::string::npos)
        {
            code = chosenParent + "/" + SanitizeCategorySlug(code);
        }

        nlohmann::json fArr = nlohmann::json::array();
        std::stringstream ss(TrimAscii(SafeUtf8(facetsCtrl->GetValue())));
        std::string tok;
        while (std::getline(ss, tok, ','))
        {
            tok = TrimAscii(tok);
            if (!tok.empty()) fArr.push_back(tok);
        }
        if (fArr.empty()) fArr = {"package", "height_mm"};

        library::PartCategoryRecord rec;
        rec.code            = code;
        rec.parent_code     = chosenParent;
        rec.display_name    = disp;
        rec.sort_order      = existing ? existing->sort_order : 900;
        rec.is_builtin      = existing ? existing->is_builtin : false;
        rec.facet_keys_json = fArr.dump();

        std::string err;
        if (!db.UpsertCategory(rec, &err))
        {
            errLbl->SetLabel(Wx("保存失败: " + err));
            return;
        }
        saved = true;
        dlg.EndModal(wxID_OK);
    });
    foot->Add(okBtn, 0);
    root->Add(foot, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(14));

    dlg.SetSizer(root);
    FitAndClampDialogToDisplay(&dlg, wxSize(520, 290), wxSize(460, 260));
    dlg.ShowModal();
    return saved;
}

bool ShowAddAlternateVendorModal(wxWindow*               aParent,
                                 LIXTEEN_WORKBENCH_HOST* aHost,
                                 const std::string&      aPartId)
{
    if (!aHost || aPartId.empty()) return false;
    const bool dark = aHost->IsDarkWorkbenchTheme();
    const auto pal  = GetMacPalette(dark);
    auto&      db   = aHost->GetPartsDatabase();

    wxDialog dlg(aParent, wxID_ANY, Wx("添加替代厂商 (AVL)"),
                 wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(&dlg, dark);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* card = new MacCardPanel(&dlg, 8);
    card->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* grid = new wxFlexGridSizer(2, dlg.FromDIP(8), dlg.FromDIP(10));
    grid->AddGrowableCol(1, 1);

    auto addRow = [&](const char* lbl, const char* hint) -> wxTextCtrl* {
        auto* l = new wxStaticText(card, wxID_ANY, Wx(lbl));
        l->SetBackgroundColour(pal.surfaceBg);
        l->SetForegroundColour(pal.textPrimary);
        grid->Add(l, 0, wxALIGN_CENTER_VERTICAL);
        auto* t = new wxTextCtrl(card, wxID_ANY);
        t->SetHint(Wx(hint));
        t->SetBackgroundColour(pal.surfaceBg);
        t->SetForegroundColour(pal.textPrimary);
        grid->Add(t, 1, wxEXPAND);
        return t;
    };

    auto* mfrCtrl   = addRow("品牌厂商", "如：Murata / YAGEO / UMW");
    auto* mpnCtrl   = addRow("厂商型号 MPN", "如：GRM155R71C104KA88D");
    auto* lcscCtrl  = addRow("立创编号", "如：C307331 (选填)");
    auto* priceCtrl = addRow("参考单价 (¥)", "如：0.015 (选填)");
    auto* stockCtrl = addRow("参考库存", "如：50000 (选填)");
    auto* urlCtrl   = addRow("采购链接", "立创 / 淘宝 / 1688 链接 (选填)");

    auto* cWrap = new wxBoxSizer(wxVERTICAL);
    cWrap->Add(grid, 0, wxEXPAND | wxALL, dlg.FromDIP(12));
    card->SetSizer(cWrap);
    root->Add(card, 1, wxEXPAND | wxALL, dlg.FromDIP(14));

    auto* errLbl = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    errLbl->SetBackgroundColour(pal.chromeBg);
    errLbl->SetForegroundColour(pal.statusAmber);
    root->Add(errLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(10));

    bool saved = false;
    auto* foot = new wxBoxSizer(wxHORIZONTAL);
    foot->AddStretchSpacer(1);
    auto* cancelBtn = new MacToolbarButton(&dlg, wxID_CANCEL, Wx("取消"), MacIconId::None, MacButtonVariant::Capsule);
    cancelBtn->SetMinHeightDip(28);
    cancelBtn->SetBackgroundColour(pal.chromeBg);
    cancelBtn->ApplyTheme(dark);
    cancelBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    foot->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(6));

    auto* okBtn = new MacToolbarButton(&dlg, wxID_OK, Wx("添加替代厂商"), MacIconId::Save, MacButtonVariant::PrimaryAccent);
    okBtn->SetMinHeightDip(28);
    okBtn->SetBackgroundColour(pal.chromeBg);
    okBtn->ApplyTheme(dark);
    okBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        library::PartAlternateRecord alt;
        alt.part_id      = aPartId;
        alt.manufacturer = TrimAscii(SafeUtf8(mfrCtrl->GetValue()));
        alt.mpn          = TrimAscii(SafeUtf8(mpnCtrl->GetValue()));
        alt.lcsc_part    = TrimAscii(SafeUtf8(lcscCtrl->GetValue()));
        alt.purchase_url = TrimAscii(SafeUtf8(urlCtrl->GetValue()));
        double pr = 0.0;
        if (priceCtrl->GetValue().ToDouble(&pr) && pr > 0.0) alt.unit_price_cny = pr;
        long st = -1;
        if (stockCtrl->GetValue().ToLong(&st) && st >= 0) alt.stock = static_cast<int>(st);
        if (alt.mpn.empty() && alt.lcsc_part.empty())
        {
            errLbl->SetLabel(Wx("请至少填写厂商型号 MPN 或立创编号"));
            return;
        }
        std::string err;
        if (!db.UpsertPartAlternate(alt, nullptr, &err))
        {
            errLbl->SetLabel(Wx("保存失败: " + err));
            return;
        }
        saved = true;
        dlg.EndModal(wxID_OK);
    });
    foot->Add(okBtn, 0);
    root->Add(foot, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(14));

    dlg.SetSizer(root);
    FitAndClampDialogToDisplay(&dlg, wxSize(480, 340), wxSize(440, 310));
    dlg.ShowModal();
    return saved;
}

bool ShowLixteenConfirmDialog(wxWindow*               aParent,
                              LIXTEEN_WORKBENCH_HOST* aHost,
                              const std::string&      aTitle,
                              const std::string&      aMessage,
                              const std::string&      aConfirmLabel,
                              bool                    aDestructive)
{
    const bool dark = aHost ? aHost->IsDarkWorkbenchTheme() : false;
    const auto pal  = GetMacPalette(dark);

    // Frameless Apple/Lixteen-styled sheet dialog — zero Windows MessageBox chrome,
    // zero system warning chime/beep, zero vibration.
    class SilentLixteenConfirmDialog : public wxDialog
    {
    public:
        SilentLixteenConfirmDialog(wxWindow*           aParentWin,
                                   const MacThemePalette& aPal,
                                   bool                aDark,
                                   const std::string&  aTitleStr,
                                   const std::string&  aMsgStr,
                                   const std::string&  aConfirmStr,
                                   bool                aDestruct)
            : wxDialog(aParentWin, wxID_ANY, Wx(aTitleStr), wxDefaultPosition, wxDefaultSize, wxBORDER_NONE)
            , m_pal(aPal)
        {
            SetBackgroundStyle(wxBG_STYLE_PAINT);
            SetBackgroundColour(aPal.surfaceBg);
            ApplyMacWindowTitlebarTheme(this, aDark);

            auto* outer = new wxBoxSizer(wxVERTICAL);
            auto* body  = new wxBoxSizer(wxHORIZONTAL);

            // Subtle circular vector badge on left (no yellow Windows exclamation icon!)
            auto* iconBadge = new wxPanel(this, wxID_ANY, wxDefaultPosition,
                                          wxSize(FromDIP(38), FromDIP(38)), wxNO_BORDER);
            iconBadge->SetBackgroundStyle(wxBG_STYLE_PAINT);
            iconBadge->SetBackgroundColour(aPal.surfaceBg);
            iconBadge->Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
            iconBadge->Bind(wxEVT_PAINT, [aPal, aDark, aDestruct, iconBadge](wxPaintEvent&) {
                wxAutoBufferedPaintDC dc(iconBadge);
                dc.SetBackground(wxBrush(aPal.surfaceBg));
                dc.Clear();
                std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
                if (!gc) return;
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                const wxSize sz = iconBadge->GetClientSize();
                const wxColour bg = aDestruct
                                        ? (aDark ? wxColour(74, 29, 36) : wxColour(254, 236, 238))
                                        : aPal.accentSoftBg;
                const wxColour fg = aDestruct ? aPal.statusRed : aPal.accentBlue;
                gc->SetBrush(wxBrush(bg));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawEllipse(1, 1, sz.x - 2, sz.y - 2);
                const double ic = iconBadge->FromDIP(18);
                DrawMacVectorIcon(*gc,
                                  aDestruct ? MacIconId::DeleteEraser : MacIconId::RuleCheck,
                                  (sz.x - ic) * 0.5, (sz.y - ic) * 0.5, ic, fg, 1.75);
            });
            body->Add(iconBadge, 0, wxALIGN_TOP | wxRIGHT, FromDIP(14));

            auto* textCol = new wxBoxSizer(wxVERTICAL);
            auto* titleLbl = new wxStaticText(this, wxID_ANY, Wx(aTitleStr));
            titleLbl->SetBackgroundColour(aPal.surfaceBg);
            titleLbl->SetForegroundColour(aPal.textPrimary);
            LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
            textCol->Add(titleLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

            auto* msgLbl = new wxStaticText(this, wxID_ANY, Wx(aMsgStr));
            msgLbl->SetBackgroundColour(aPal.surfaceBg);
            msgLbl->SetForegroundColour(aPal.textSecondary);
            LixteenSetWindowFontRole(msgLbl, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
            msgLbl->Wrap(FromDIP(348));
            textCol->Add(msgLbl, 0, wxEXPAND);

            body->Add(textCol, 1, wxEXPAND);
            outer->Add(body, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(20));

            // Hairline divider
            auto* div = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 1), wxNO_BORDER);
            div->SetBackgroundColour(aPal.hairline);
            outer->Add(div, 0, wxEXPAND | wxTOP, FromDIP(16));

            // Footer actions
            auto* foot = new wxBoxSizer(wxHORIZONTAL);
            foot->AddStretchSpacer(1);

            auto* cancelBtn = new MacToolbarButton(this, wxID_CANCEL, Wx("取消"),
                                                   MacIconId::None, MacButtonVariant::Capsule);
            cancelBtn->SetMinHeightDip(30);
            cancelBtn->SetBackgroundColour(aPal.surfaceBg);
            cancelBtn->ApplyTheme(aDark);
            cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
            foot->Add(cancelBtn, 0, wxRIGHT, FromDIP(8));

            auto* okBtn = new MacToolbarButton(
                this, wxID_OK, Wx(aConfirmStr.empty() ? "确认" : aConfirmStr),
                MacIconId::None,
                aDestruct ? MacButtonVariant::DangerSoft : MacButtonVariant::PrimaryAccent);
            okBtn->SetMinHeightDip(30);
            okBtn->SetBackgroundColour(aPal.surfaceBg);
            okBtn->ApplyTheme(aDark);
            okBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
            foot->Add(okBtn, 0);

            outer->Add(foot, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(14));
            SetSizerAndFit(outer);
            SetMinSize(wxSize(FromDIP(428), GetSize().y));
            SetSize(wxSize(std::max(FromDIP(428), GetSize().x), GetSize().y));

            Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
            Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
                wxAutoBufferedPaintDC dc(this);
                dc.SetBackground(wxBrush(m_pal.surfaceBg));
                dc.Clear();
                std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
                if (!gc) return;
                const wxSize sz = GetClientSize();
                gc->SetBrush(*wxTRANSPARENT_BRUSH);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_pal.hairline, 1.0)));
                gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(10));
            });

            // Silent ESC to cancel (never emits system beep)
            Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& e) {
                if (e.GetKeyCode() == WXK_ESCAPE)
                {
                    EndModal(wxID_CANCEL);
                    return;
                }
                e.Skip();
            });

            // Smooth drag-to-move on blank card space
            Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& e) {
                m_dragging   = true;
                m_dragOffset = ClientToScreen(e.GetPosition()) - GetPosition();
                if (!HasCapture()) CaptureMouse();
            });
            Bind(wxEVT_MOTION, [this](wxMouseEvent& e) {
                if (m_dragging && e.Dragging())
                {
                    Move(ClientToScreen(e.GetPosition()) - m_dragOffset);
                }
            });
            Bind(wxEVT_LEFT_UP, [this](wxMouseEvent&) {
                if (m_dragging)
                {
                    m_dragging = false;
                    if (HasCapture()) ReleaseMouse();
                }
            });
            Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { m_dragging = false; });

            if (aParentWin) CentreOnParent();
            else CentreOnScreen();
        }

    private:
        MacThemePalette m_pal;
        bool            m_dragging = false;
        wxPoint         m_dragOffset;
    };

    SilentLixteenConfirmDialog dlg(aParent, pal, dark, aTitle, aMessage, aConfirmLabel, aDestructive);
    return dlg.ShowModal() == wxID_OK;
}

}  // namespace lixteen::wb
