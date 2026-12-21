#include "kicad_wb/lixteen_lcsc_import_dialog.h"
#include "kicad_wb/lixteen_safe_open.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/str.h"

#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/mstream.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <wx/vlbox.h>
#include <wx/weakref.h>

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace lixteen::wb
{

namespace
{

inline std::string Utf8(const wxString& s) { return lixteen::wb::SafeUtf8(s); }
using lixteen::wb::Wx;

}  // namespace

class LcscPhotoPreviewPanel : public wxPanel
{
public:
    LcscPhotoPreviewPanel(wxWindow* aParent, LIXTEEN_THEME_MODE aMode)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_mode(aMode)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(240, 180)));
        Bind(wxEVT_PAINT, &LcscPhotoPreviewPanel::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetPhotoBytes(const std::string& aBytes, const std::string& aCaption)
    {
        m_caption = aCaption;
        m_bmp     = wxNullBitmap;
        if (!aBytes.empty())
        {
            wxMemoryInputStream mis(aBytes.data(), aBytes.size());
            wxImage img;
            if (img.LoadFile(mis, wxBITMAP_TYPE_ANY) && img.IsOk())
            {
                m_bmp = wxBitmap(img);
            }
        }
        Refresh(false);
    }

    void ApplyTheme(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        Refresh(false);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_mode);
        const wxSize sz = GetClientSize();
        dc.SetBackground(wxBrush(pal.subBarBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        gc->SetPen(wxPen(pal.hairline, 1.0));
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

        if (m_bmp.IsOk())
        {
            const int pad = FromDIP(10);
            const double availW = std::max(10.0, static_cast<double>(sz.x - pad * 2));
            const double availH = std::max(10.0, static_cast<double>(sz.y - pad * 2 - FromDIP(20)));
            const double scale  = std::min(availW / m_bmp.GetWidth(), availH / m_bmp.GetHeight());
            const double dw     = m_bmp.GetWidth() * scale;
            const double dh     = m_bmp.GetHeight() * scale;
            const double dx     = (sz.x - dw) * 0.5;
            const double dy     = pad + (availH - dh) * 0.5;
            gc->DrawBitmap(m_bmp, dx, dy, dw, dh);
        }
        else
        {
            wxFont f = GetFont();
            f.SetPointSize(9);
            gc->SetFont(f, pal.textSecondary);
            const wxString msg = m_caption.empty() ? Wx("输入立创编号 (C25804) 或型号 (DF40C-90DS-0.4V(51)) 预览实物图与 3D")
                                                   : Wx(m_caption);
            double tw = 0, th = 0, td = 0, te = 0;
            gc->GetTextExtent(msg, &tw, &th, &td, &te);
            gc->DrawText(msg, std::max(8.0, (sz.x - tw) * 0.5), (sz.y - th) * 0.5);
            return;
        }

        if (!m_caption.empty())
        {
            wxFont cf = GetFont();
            cf.SetPointSize(8);
            gc->SetFont(cf, pal.textSecondary);
            gc->DrawText(Wx(m_caption), FromDIP(10), sz.y - FromDIP(20));
        }
    }

    LIXTEEN_THEME_MODE m_mode = LIXTEEN_THEME_MODE::DARK;
    wxBitmap           m_bmp;
    std::string        m_caption;
};

class LcscSearchResultsListBox : public wxVListBox
{
public:
    LcscSearchResultsListBox(LIXTEEN_LCSC_IMPORT_DIALOG* aOwner, wxWindow* aParent)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_owner(aOwner)
    {
        SetMinSize(FromDIP(wxSize(-1, 140)));
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& e) {
            const int row = VirtualHitTest(e.GetPosition().y);
            if (row >= 0 && m_owner && static_cast<size_t>(row) < m_owner->m_searchItems.size() &&
                e.GetPosition().x <= FromDIP(34))
            {
                const auto& it = m_owner->m_searchItems[static_cast<size_t>(row)];
                m_owner->toggleBatchChecked(it.lcsc_part);
                RefreshRow(static_cast<size_t>(row));
                return;
            }
            e.Skip();
        });
        Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& e) {
            if (e.GetPosition().x <= FromDIP(34)) return;
            const int row = VirtualHitTest(e.GetPosition().y);
            if (row >= 0 && m_owner && static_cast<size_t>(row) < m_owner->m_searchItems.size())
            {
                const auto& it = m_owner->m_searchItems[static_cast<size_t>(row)];
                if (m_owner->m_queryCtrl) m_owner->m_queryCtrl->ChangeValue(Wx(it.lcsc_part));
                m_owner->startFetchComponent(it.lcsc_part);
            }
        });
    }

    void RefreshCount()
    {
        SetItemCount(m_owner ? m_owner->m_searchItems.size() : 0);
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
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(42)); }

    void OnDrawBackground(wxDC& dc, const wxRect& r, size_t n) const override
    {
        if (!m_owner) return;
        const auto pal = GetMacPalette(m_mode);
        dc.SetBrush(wxBrush(IsSelected(n) ? pal.accentSoftBg : pal.surfaceBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(r);
        dc.SetPen(wxPen(pal.hairline, 1));
        dc.DrawLine(r.x + FromDIP(8), r.GetBottom(), r.GetRight() - FromDIP(8), r.GetBottom());
    }

    void OnDrawItem(wxDC& dc, const wxRect& r, size_t n) const override
    {
        if (!m_owner || n >= m_owner->m_searchItems.size()) return;
        const auto& it  = m_owner->m_searchItems[n];
        const auto  pal = GetMacPalette(m_mode);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const wxFont fb = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD);
        const wxFont fn = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        double       fth = 0.0, ftw = 0.0;
        gc->SetFont(fb, pal.textPrimary);
        gc->GetTextExtent(wxS("Ag"), &ftw, &fth);
        const int textY = r.y + std::max(FromDIP(4), static_cast<int>((r.height - fth) * 0.5));

        const int xCheck = r.x + FromDIP(9);
        const int cbSz   = FromDIP(15);
        const int cbY    = r.y + (r.height - cbSz) / 2;
        const bool isChecked = m_owner->isBatchChecked(it.lcsc_part);
        if (isChecked)
        {
            gc->SetBrush(wxBrush(pal.accentBlue));
            gc->SetPen(wxPen(pal.accentBlue, 1));
            gc->DrawRoundedRectangle(xCheck, cbY, cbSz, cbSz, FromDIP(4));
            gc->SetPen(wxPen(wxColour(255, 255, 255), 2));
            wxGraphicsPath ck = gc->CreatePath();
            ck.MoveToPoint(xCheck + cbSz * 0.22, cbY + cbSz * 0.52);
            ck.AddLineToPoint(xCheck + cbSz * 0.44, cbY + cbSz * 0.74);
            ck.AddLineToPoint(xCheck + cbSz * 0.80, cbY + cbSz * 0.28);
            gc->StrokePath(ck);
        }
        else
        {
            gc->SetBrush(wxBrush(pal.surfaceBg));
            gc->SetPen(wxPen(pal.btnCapsuleBorder, 1));
            gc->DrawRoundedRectangle(xCheck, cbY, cbSz, cbSz, FromDIP(4));
        }

        const int xCode  = r.x + FromDIP(34);
        const int wCode  = FromDIP(106);
        const int xMpn   = xCode + wCode + FromDIP(6);
        const int wMpn   = FromDIP(190);
        const int xBrand = xMpn + wMpn + FromDIP(8);
        const int wBrand = FromDIP(104);
        const int xPkg   = xBrand + wBrand + FromDIP(8);
        const bool justImported = m_owner->isImportedInSession(it.lcsc_part);
        const bool inLib        = !justImported && m_owner->isCodeInLibrary(it.lcsc_part);
        const int  wTag         = (justImported || inLib) ? FromDIP(78) : 0;
        const int  xPrice       = r.GetRight() - FromDIP(174);
        const int  xTag         = xPrice - wTag - (wTag > 0 ? FromDIP(6) : 0);
        const int  wPkg         = std::max(FromDIP(52), xTag - xPkg - FromDIP(8));

        // 1. LCSC Code (+ Basic tag)
        const bool isBasic = (lixteen::util::ToLowerAscii(it.jlcpcb_class) == "basic");
        gc->Clip(xCode, r.y, wCode, r.height);
        gc->SetFont(fb, isBasic ? pal.statusGreen : pal.accentSoftFg);
        gc->DrawText(Wx(it.lcsc_part + (isBasic ? " ·基础" : "")), xCode, textY);
        gc->ResetClip();

        // 2. MPN (bold)
        gc->Clip(xMpn, r.y, wMpn, r.height);
        gc->SetFont(fb, pal.textPrimary);
        gc->DrawText(Wx(it.mpn), xMpn, textY);
        gc->ResetClip();

        // 3. Brand
        gc->Clip(xBrand, r.y, wBrand, r.height);
        gc->SetFont(fn, pal.textSecondary);
        gc->DrawText(Wx(it.manufacturer.empty() ? "-" : it.manufacturer), xBrand, textY);
        gc->ResetClip();

        // 4. Package
        gc->Clip(xPkg, r.y, wPkg, r.height);
        gc->SetFont(fn, pal.textSecondary);
        gc->DrawText(Wx(it.package_raw.empty() ? "-" : it.package_raw), xPkg, textY);
        gc->ResetClip();

        // 4.5 Imported success pill
        if (wTag > 0)
        {
            const int pillH = FromDIP(20);
            const int pillY = r.y + (r.height - pillH) / 2;
            const wxColour pillBg = justImported
                                        ? (pal.dark ? wxColour(20, 83, 45) : wxColour(220, 252, 231))
                                        : (pal.dark ? wxColour(30, 58, 42) : wxColour(236, 253, 245));
            gc->SetBrush(wxBrush(pillBg));
            gc->SetPen(wxPen(pal.statusGreen, 1));
            gc->DrawRoundedRectangle(xTag, pillY, wTag, pillH, pillH * 0.5);
            wxFont tf = GetFont();
            tf.SetPointSize(7);
            tf.SetWeight(wxFONTWEIGHT_BOLD);
            gc->SetFont(tf, pal.statusGreen);
            const wxString tagTxt = Wx(justImported ? "✓ 导入成功" : "✓ 已在库中");
            double tw = 0, th = 0, td = 0, te = 0;
            gc->GetTextExtent(tagTxt, &tw, &th, &td, &te);
            gc->DrawText(tagTxt, xTag + (wTag - tw) * 0.5, pillY + (pillH - th) * 0.5);
        }

        // 5. Price & Stock
        char priceBuf[96]{};
        if (it.unit_price_cny > 0.0 && it.stock >= 0)
            std::snprintf(priceBuf, sizeof(priceBuf), "¥%.3f · 库存 %d", it.unit_price_cny, it.stock);
        else if (it.stock >= 0)
            std::snprintf(priceBuf, sizeof(priceBuf), "库存 %d", it.stock);
        else
            std::snprintf(priceBuf, sizeof(priceBuf), "双击拉取全套+3D");
        gc->Clip(xPrice, r.y, FromDIP(170), r.height);
        gc->SetFont(fn, it.stock > 0 ? pal.statusGreen : pal.textSecondary);
        gc->DrawText(Wx(priceBuf), xPrice, textY);
        gc->ResetClip();
    }

private:
    LIXTEEN_LCSC_IMPORT_DIALOG* m_owner = nullptr;
    LIXTEEN_THEME_MODE          m_mode  = LIXTEEN_THEME_MODE::DARK;
};

LIXTEEN_LCSC_IMPORT_DIALOG::LIXTEEN_LCSC_IMPORT_DIALOG(wxWindow*               aParent,
                                                       LIXTEEN_WORKBENCH_HOST* aHost,
                                                       const std::string&      aInitialQuery)
    : wxDialog(aParent, wxID_ANY,
               Wx("立创商城 / EasyEDA 一键导入（符号 + 封装 + 3D + 行情）"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_themeMode(aHost ? aHost->GetWorkbenchThemeMode() : LIXTEEN_THEME_MODE::DARK)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    // Header
    {
        m_titleLbl = new wxStaticText(this, wxID_ANY, Wx("立创 / LCSC 器件全套导入"));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
        root->Add(m_titleLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

        m_subtitleLbl = new wxStaticText(
            this, wxID_ANY,
            Wx("阻容小封装自动复用 Lixteen 标准库，IC / 连接器 / 模块等 1:1 直转立创官方原理图符号、PCB 封装与彩色 3D 模型"));
        LixteenSetWindowFontRole(m_subtitleLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        root->Add(m_subtitleLbl, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(10));
    }

    // Search / input bar
    {
        m_queryCard = new MacCardPanel(this, 8);
        auto* qRow  = new wxBoxSizer(wxHORIZONTAL);
        m_queryCtrl = new wxTextCtrl(m_queryCard, wxID_ANY, Wx(aInitialQuery),
                                     wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxTE_PROCESS_ENTER);
        m_queryCtrl->SetHint(Wx("输入立创编号 (如 C25804 / C14663)、立创商品链接或型号关键词 (如 AMS1117 / STM32G031)..."));
        m_queryCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { onFetchOrSearch(); });
        qRow->Add(m_queryCtrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(8));

        m_fetchBtn = new MacToolbarButton(m_queryCard, wxID_ANY, Wx("拉取全套+3D"),
                                          MacIconId::SmartImport, MacButtonVariant::PrimaryAccent);
        m_fetchBtn->SetMinHeightDip(28);
        m_fetchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onFetchOrSearch(); });
        qRow->Add(m_fetchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_searchBtn = new MacToolbarButton(m_queryCard, wxID_ANY, Wx("搜立创目录"),
                                           MacIconId::SearchSpotlight, MacButtonVariant::Capsule);
        m_searchBtn->SetMinHeightDip(28);
        m_searchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            startCatalogSearch(Utf8(m_queryCtrl ? m_queryCtrl->GetValue() : wxString()), false);
        });
        qRow->Add(m_searchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_queryCard->SetSizer(qRow);
        root->Add(m_queryCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    }

    // Collapsible search hits card (with per-row checkboxes + 1-click batch import toolbar)
    {
        m_hitsCard = new MacCardPanel(this, 8);
        auto* hs   = new wxBoxSizer(wxVERTICAL);

        auto* batchRow = new wxBoxSizer(wxHORIZONTAL);
        m_batchSelectAllBtn = new MacToolbarButton(m_hitsCard, wxID_ANY, Wx("全选本页"),
                                                   MacIconId::None, MacButtonVariant::Capsule);
        m_batchSelectAllBtn->SetMinHeightDip(24);
        m_batchSelectAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            for (const auto& it : m_searchItems)
            {
                if (!it.lcsc_part.empty() && !isBatchChecked(it.lcsc_part))
                    m_batchCheckedCodes.push_back(it.lcsc_part);
            }
            if (m_hitsList) m_hitsList->Refresh(false);
            updateBatchToolbarUi();
        });
        batchRow->Add(m_batchSelectAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_batchClearBtn = new MacToolbarButton(m_hitsCard, wxID_ANY, Wx("清空勾选"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        m_batchClearBtn->SetMinHeightDip(24);
        m_batchClearBtn->Enable(false);
        m_batchClearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_batchCheckedCodes.clear();
            if (m_hitsList) m_hitsList->Refresh(false);
            updateBatchToolbarUi();
        });
        batchRow->Add(m_batchClearBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_batchCountBadge = new MacStatusBadge(m_hitsCard, Wx("已勾选 0 项"), MacBadgeTone::Neutral, false);
        batchRow->Add(m_batchCountBadge, 0, wxALIGN_CENTER_VERTICAL);
        batchRow->AddStretchSpacer(1);

        m_batchImportBtn = new MacToolbarButton(m_hitsCard, wxID_ANY, Wx("一键批量导入勾选 (0)"),
                                                MacIconId::SmartImport, MacButtonVariant::PrimaryAccent);
        m_batchImportBtn->SetMinHeightDip(25);
        m_batchImportBtn->Enable(false);
        m_batchImportBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onBatchImportChecked(); });
        batchRow->Add(m_batchImportBtn, 0, wxALIGN_CENTER_VERTICAL);

        hs->Add(batchRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        m_hitsList = new LcscSearchResultsListBox(this, m_hitsCard);
        hs->Add(m_hitsList, 1, wxEXPAND | wxALL, FromDIP(4));
        m_hitsCard->SetSizer(hs);
        m_hitsCard->Hide();
        root->Add(m_hitsCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    }

    // Main split body
    {
        auto* bodyRow = new wxBoxSizer(wxHORIZONTAL);

        // Left: Photo + 3D/DFM/Reuse badges + Commercial quote
        m_previewCard = new MacCardPanel(this, 10);
        m_previewCard->SetMinSize(FromDIP(wxSize(310, -1)));
        auto* pvSz = new wxBoxSizer(wxVERTICAL);

        m_photoPanel = new LcscPhotoPreviewPanel(m_previewCard, m_themeMode);
        pvSz->Add(m_photoPanel, 1, wxEXPAND | wxALL, FromDIP(10));

        auto* badgeRow = new wxBoxSizer(wxHORIZONTAL);
        m_3dBadge    = new MacStatusBadge(m_previewCard, Wx("3D 待拉取"), MacBadgeTone::Neutral, true);
        m_dfmBadge   = new MacStatusBadge(m_previewCard, Wx("0.10mm 细丝印"), MacBadgeTone::Neutral, false);
        badgeRow->Add(m_3dBadge, 0, wxRIGHT, FromDIP(6));
        badgeRow->Add(m_dfmBadge, 0);
        pvSz->Add(badgeRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

        m_reuseBadge = new MacStatusBadge(m_previewCard, Wx("封装去重状态：待检索"), MacBadgeTone::Neutral, true);
        pvSz->Add(m_reuseBadge, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

        m_commercialLbl = new wxStaticText(m_previewCard, wxID_ANY, Wx("库存：-   |   参考单价：-"));
        LixteenSetWindowFontRole(m_commercialLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        pvSz->Add(m_commercialLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

        auto* linkRow = new wxBoxSizer(wxHORIZONTAL);
        m_openDsBtn = new MacToolbarButton(m_previewCard, wxID_ANY, Wx("打开规格书"),
                                           MacIconId::DocumentSheet, MacButtonVariant::Capsule);
        m_openDsBtn->SetMinHeightDip(26);
        m_openDsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_fetched.datasheet_url.empty()) (void)lixteen::wb::LaunchUntrustedWebUrl(m_fetched.datasheet_url);
        });
        linkRow->Add(m_openDsBtn, 1, wxRIGHT, FromDIP(6));

        m_openLcscBtn = new MacToolbarButton(m_previewCard, wxID_ANY, Wx("立创商品页"),
                                             MacIconId::OpenFolder, MacButtonVariant::Capsule);
        m_openLcscBtn->SetMinHeightDip(26);
        m_openLcscBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_fetched.purchase_url.empty()) (void)lixteen::wb::LaunchUntrustedWebUrl(m_fetched.purchase_url);
        });
        linkRow->Add(m_openLcscBtn, 1);
        pvSz->Add(linkRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        m_previewCard->SetSizer(pvSz);
        bodyRow->Add(m_previewCard, 0, wxEXPAND | wxRIGHT, FromDIP(10));

        // Right: Unified Standard Naming & Commercial Fields Form
        m_formCard = new MacCardPanel(this, 10);
        auto* fmSz = new wxBoxSizer(wxVERTICAL);

        m_rawFpLbl = new wxStaticText(m_formCard, wxID_ANY, Wx("原始封装名：-  →  自动转为 Lixteen 统一标准"));
        LixteenSetWindowFontRole(m_rawFpLbl, LIXTEEN_FONT_ROLE::CAPTION);
        fmSz->Add(m_rawFpLbl, 0, wxEXPAND | wxALL, FromDIP(10));

        auto* grid = new wxFlexGridSizer(2, FromDIP(7), FromDIP(10));
        grid->AddGrowableCol(1, 1);
        auto addRow = [&](const char* lbl, wxTextCtrl*& ctrl, const char* hint = "") {
            grid->Add(new wxStaticText(m_formCard, wxID_ANY, Wx(lbl)), 0, wxALIGN_CENTER_VERTICAL);
            ctrl = new wxTextCtrl(m_formCard, wxID_ANY);
            ctrl->SetMinSize(FromDIP(wxSize(-1, 26)));
            if (hint[0] != '\0') ctrl->SetHint(Wx(hint));
            grid->Add(ctrl, 1, wxEXPAND);
        };
        addRow("标准封装名", m_stdFpCtrl, "例如 QFN-32_5x5_P0.5_EP3.4x3.4");
        addRow("标准符号名", m_stdSymCtrl, "例如 STM32G031K8U6_QFN32");
        addRow("标准化分类", m_catCtrl, "resistor / capacitor / inductor / power_ic / mcu_mpu...");
        addRow("参数值 Value", m_valCtrl, "例如 100nF 16V / AMS1117-3.3");
        addRow("型号 MPN", m_mpnCtrl);
        addRow("关键规格", m_specsCtrl);
        addRow("拓展采购链接", m_purchaseCtrl, "可选：淘宝 / 1688 / 供应商采购 URL");
        fmSz->Add(grid, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

        auto* optRow = new wxBoxSizer(wxHORIZONTAL);
        m_reuseToggleBtn = new MacToolbarButton(m_formCard, wxID_ANY, Wx("☑ 阻容复用标准库 · IC 1:1 用立创原版"),
                                                MacIconId::SyncEco, MacButtonVariant::Capsule);
        m_reuseToggleBtn->SetMinHeightDip(28);
        m_reuseToggleBtn->SetActive(m_reuseExistingFp);
        m_reuseToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_reuseExistingFp = !m_reuseExistingFp;
            m_reuseToggleBtn->SetActive(m_reuseExistingFp);
            m_reuseToggleBtn->SetLabel(Wx(m_reuseExistingFp ? "☑ 阻容复用标准库 · IC 1:1 用立创原版" : "☐ 全部 1:1 使用立创官方原版封装"));
        });
        optRow->Add(m_reuseToggleBtn, 1, wxRIGHT, FromDIP(6));

        m_3dToggleBtn = new MacToolbarButton(m_formCard, wxID_ANY, Wx("☑ 已开启 · 同步保存 3D 模型"),
                                             MacIconId::View3D, MacButtonVariant::Capsule);
        m_3dToggleBtn->SetMinHeightDip(28);
        m_3dToggleBtn->SetActive(m_download3d);
        m_3dToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_download3d = !m_download3d;
            m_3dToggleBtn->SetActive(m_download3d);
            m_3dToggleBtn->SetLabel(Wx(m_download3d ? "☑ 已开启 · 同步保存 3D 模型" : "☐ 已关闭 · 不保存 3D 模型"));
        });
        optRow->Add(m_3dToggleBtn, 1);
        fmSz->Add(optRow, 0, wxEXPAND | wxALL, FromDIP(12));

        m_formCard->SetSizer(fmSz);
        bodyRow->Add(m_formCard, 1, wxEXPAND);

        root->Add(bodyRow, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(14));
    }

    // Footer
    {
        auto* foot = new wxBoxSizer(wxHORIZONTAL);
        m_importSuccessBadge = new MacStatusBadge(this, Wx("✓ 导入成功"), MacBadgeTone::Success, true);
        m_importSuccessBadge->Hide();
        foot->Add(m_importSuccessBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_statusLbl = new wxStaticText(this, wxID_ANY, Wx("就绪：输入立创编号 Cxxxxx 或型号关键词开始导入"));
        foot->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_cancelBtn = new MacToolbarButton(this, wxID_CANCEL, Wx("取消"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_cancelBtn->SetMinHeightDip(30);
        m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            EndModal(m_didImport ? wxID_OK : wxID_CANCEL);
        });
        foot->Add(m_cancelBtn, 0, wxRIGHT, FromDIP(8));

        m_commitBtn = new MacToolbarButton(this, wxID_OK, Wx("一键导入统一库"),
                                           MacIconId::Save, MacButtonVariant::PrimaryAccent);
        m_commitBtn->SetMinHeightDip(30);
        m_commitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onCommitImport(); });
        foot->Add(m_commitBtn, 0);

        root->Add(foot, 0, wxEXPAND | wxALL, FromDIP(14));
    }

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& ev) {
        if (m_uiAlive) m_uiAlive->RequestClose();
        if (m_didImport && IsModal())
        {
            EndModal(wxID_OK);
            return;
        }
        ev.Skip();
    });

    SetSizer(root);
    FitAndClampDialogToDisplay(this, wxSize(900, 620), wxSize(760, 520));
    applyTheme();

    if (!aInitialQuery.empty())
    {
        CallAfter([this]() { onFetchOrSearch(); });
    }
}

LIXTEEN_LCSC_IMPORT_DIALOG::~LIXTEEN_LCSC_IMPORT_DIALOG()
{
    if (m_uiAlive) m_uiAlive->RequestClose();
    joinWorker();
}

void LIXTEEN_LCSC_IMPORT_DIALOG::joinWorker()
{
    if (m_worker.joinable())
    {
        m_worker.join();
    }
}

void LIXTEEN_LCSC_IMPORT_DIALOG::applyTheme()
{
    const MacThemePalette pal = GetMacPalette(m_themeMode);
    const bool dark = pal.dark;
    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, dark);

    auto styleCard = [&](MacCardPanel* c) {
        if (c) c->SetCardColours(pal.surfaceBg, pal.hairline);
    };
    styleCard(m_queryCard);
    styleCard(m_hitsCard);
    styleCard(m_previewCard);
    styleCard(m_formCard);

    if (m_photoPanel) m_photoPanel->ApplyTheme(m_themeMode);
    if (m_hitsList) m_hitsList->ApplyTheme(m_themeMode);

    std::function<void(wxWindow*, const wxColour&)> walk = [&](wxWindow* w, const wxColour& bg) {
        if (!w) return;
        wxColour myBg = bg;
        if (dynamic_cast<MacCardPanel*>(w)) myBg = pal.surfaceBg;
        if (auto* b = dynamic_cast<MacToolbarButton*>(w)) { b->SetBackgroundColour(bg); b->ApplyTheme(dark); }
        else if (auto* bdg = dynamic_cast<MacStatusBadge*>(w)) { bdg->SetBackgroundColour(bg); bdg->ApplyTheme(dark); }
        else if (auto* st = dynamic_cast<wxStaticText*>(w)) {
            st->SetBackgroundColour(bg);
            st->SetForegroundColour((st == m_subtitleLbl || st == m_rawFpLbl || st == m_commercialLbl || st == m_statusLbl)
                                        ? pal.textSecondary : pal.textPrimary);
        }
        else if (auto* tc = dynamic_cast<wxTextCtrl*>(w)) {
            tc->SetBackgroundColour(pal.surfaceBg);
            tc->SetForegroundColour(pal.textPrimary);
        }
        for (wxWindowList::compatibility_iterator n = w->GetChildren().GetFirst(); n; n = n->GetNext())
            walk(n->GetData(), myBg);
    };
    walk(this, pal.chromeBg);
    Refresh();
}

void LIXTEEN_LCSC_IMPORT_DIALOG::setStatus(const wxString& aMsg, bool aWarn, bool aSuccess)
{
    if (!m_statusLbl) return;
    const MacThemePalette pal = GetMacPalette(m_themeMode);
    m_statusLbl->SetForegroundColour(aWarn ? pal.statusAmber : (aSuccess ? pal.statusGreen : pal.textSecondary));
    m_statusLbl->SetLabel(aMsg);
}

void LIXTEEN_LCSC_IMPORT_DIALOG::onFetchOrSearch()
{
    if (!m_queryCtrl) return;
    const std::string q = Utf8(m_queryCtrl->GetValue());
    if (q.empty())
    {
        setStatus(Wx("请输入立创编号 (如 C25804) 或型号关键词 (如 DF40C-90DS-0.4V(51))"), true);
        return;
    }
    const std::string code = library::ExtractLcscCodeFromInput(q);
    if (!code.empty())
    {
        startFetchComponent(code);
        return;
    }
    // If user already ran a search for this query and highlighted a candidate row, fetch that row directly
    if (m_hitsList && m_hitsCard && m_hitsCard->IsShown() && q == m_lastSearchQuery)
    {
        const int sel = m_hitsList->GetSelection();
        if (sel >= 0 && static_cast<size_t>(sel) < m_searchItems.size())
        {
            const std::string picked = m_searchItems[static_cast<size_t>(sel)].lcsc_part;
            if (!picked.empty())
            {
                m_queryCtrl->ChangeValue(Wx(picked));
                startFetchComponent(picked);
                return;
            }
        }
    }
    startCatalogSearch(q, true);
}

void LIXTEEN_LCSC_IMPORT_DIALOG::startFetchComponent(const std::string& aCodeOrUrl)
{
    if (m_busy.load() || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    joinWorker();
    m_uiAlive->cancel.store(false);
    m_busy.store(true);
    updateBatchToolbarUi();
    setStatus(Wx("正在从立创 / EasyEDA 拉取原理图符号、PCB 封装、3D 模型与实时库存..."));

    library::LcscImportOptions opts;
    opts.download_3d                    = m_download3d;
    opts.download_photo                 = true;
    opts.reuse_existing_footprint       = m_reuseExistingFp;
    opts.reuse_only_standard_small_fp   = true;
    opts.preserve_original_lcsc_symbol  = true;

    const auto alive = m_uiAlive;
    m_worker = std::thread([this, alive, aCodeOrUrl, opts]() {
        library::LcscFetchedComponent res;
        try
        {
            const auto* dbPtr = m_host ? &m_host->GetPartsDatabase() : nullptr;
            res = library::FetchLcscComponentFull(aCodeOrUrl, dbPtr, opts);
        }
        catch (const std::exception& ex)
        {
            res.ok    = false;
            res.error = std::string("拉取过程发生异常: ") + ex.what();
        }
        catch (...)
        {
            res.ok    = false;
            res.error = "拉取过程发生未知异常";
        }
        if (alive->IsCancelled()) return;
        PostToUiIfAlive(alive, this, [res = std::move(res)](LIXTEEN_LCSC_IMPORT_DIALOG* self) {
            self->m_busy.store(false);
            self->updateBatchToolbarUi();
            self->onFetchCompleted(res);
        });
    });
}

void LIXTEEN_LCSC_IMPORT_DIALOG::startCatalogSearch(const std::string& aKeyword, bool aAutoFetchExactMatch)
{
    if (m_busy.load() || aKeyword.empty() || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    joinWorker();
    m_uiAlive->cancel.store(false);
    m_busy.store(true);
    updateBatchToolbarUi();
    m_lastSearchQuery      = aKeyword;
    m_autoFetchAfterSearch = aAutoFetchExactMatch;
    setStatus(Wx("正在检索立创商城器件目录: " + aKeyword + " ..."));

    const auto alive = m_uiAlive;
    m_worker = std::thread([this, alive, aKeyword]() {
        std::string err;
        std::vector<library::LcscSearchItem> hits;
        try
        {
            hits = library::SearchLcscCatalog(aKeyword, &err);
        }
        catch (const std::exception& ex)
        {
            err = std::string("检索过程发生异常: ") + ex.what();
        }
        catch (...)
        {
            err = "检索过程发生未知异常";
        }
        if (alive->IsCancelled()) return;
        PostToUiIfAlive(alive, this, [hits = std::move(hits), err = std::move(err)](LIXTEEN_LCSC_IMPORT_DIALOG* self) {
            self->m_busy.store(false);
            self->updateBatchToolbarUi();
            self->onSearchCompleted(hits, err);
        });
    });
}

void LIXTEEN_LCSC_IMPORT_DIALOG::onSearchCompleted(const std::vector<library::LcscSearchItem>& aItems,
                                                   const std::string&                          aErr)
{
    m_searchItems = aItems;
    if (m_hitsList)
    {
        m_hitsList->RefreshCount();
        m_hitsList->SetSelection(m_searchItems.empty() ? wxNOT_FOUND : 0);
    }
    if (m_hitsCard) m_hitsCard->Show(!m_searchItems.empty() || !m_batchCheckedCodes.empty());
    updateBatchToolbarUi();
    Layout();

    if (m_searchItems.empty())
    {
        m_autoFetchAfterSearch = false;
        setStatus(Wx(!aErr.empty() ? aErr : "未检索到立创候选物料，可尝试缩短型号关键词或直接输入 Cxxxxx 立创编号"), true);
        return;
    }

    const bool autoFetch = m_autoFetchAfterSearch;
    m_autoFetchAfterSearch = false;

    if (autoFetch)
    {
        const auto& top = m_searchItems[0];
        auto normAlnum = [](const std::string& s) {
            std::string o;
            for (unsigned char c : s)
                if (std::isalnum(c)) o.push_back(static_cast<char>(std::tolower(c)));
            return o;
        };
        const bool exactHit = (m_searchItems.size() == 1) ||
                              (lixteen::util::ToLowerAscii(top.mpn) == lixteen::util::ToLowerAscii(m_lastSearchQuery)) ||
                              (!m_lastSearchQuery.empty() && normAlnum(top.mpn) == normAlnum(m_lastSearchQuery));
        if (exactHit && !top.lcsc_part.empty())
        {
            setStatus(Wx("✓ 精确命中 " + top.lcsc_part + " (" + top.mpn + ")，正在自动拉取符号 + 封装 + 3D 模型..."));
            startFetchComponent(top.lcsc_part);
            return;
        }
    }

    setStatus(Wx("✓ 检索到 " + std::to_string(m_searchItems.size()) + " 个立创候选物料，双击任意一行或选中后点击「拉取全套+3D」"));
}

void LIXTEEN_LCSC_IMPORT_DIALOG::onFetchCompleted(const library::LcscFetchedComponent& aFetched)
{
    m_fetched = aFetched;
    if (!aFetched.ok)
    {
        setStatus(Wx("拉取失败：" + aFetched.error), true);
        return;
    }

    if (m_photoPanel)
    {
        m_photoPanel->SetPhotoBytes(aFetched.image_bytes, aFetched.lcsc_part + " · " + aFetched.mpn);
    }
    if (m_3dBadge)
    {
        m_3dBadge->SetBadge(
            Wx(aFetched.has_real_3d_model ? "✓ 已拉取立创 3D (.wrl)" : "无现成 3D（将保留标准封装）"),
            aFetched.has_real_3d_model ? MacBadgeTone::Success : MacBadgeTone::Warning, true);
    }
    if (m_dfmBadge)
    {
        const int fixed = aFetched.dfm_audit.fixed_count;
        m_dfmBadge->SetBadge(
            Wx(fixed > 0 ? ("0.10mm 细丝印 · 自动修复 " + std::to_string(fixed) + " 项") : "0.10mm 细丝印 · DFM 通过"),
            MacBadgeTone::Success, false);
    }
    if (m_reuseBadge)
    {
        if (aFetched.footprint_exists_in_db && !aFetched.used_original_lcsc_footprint)
        {
            m_reuseBadge->SetBadge(
                Wx("✓ 复用标准小封装: " + aFetched.existing_fp_id),
                MacBadgeTone::Success, true);
        }
        else if (aFetched.used_original_lcsc_footprint)
        {
            m_reuseBadge->SetBadge(
                Wx("✓ 1:1 直转立创官方封装: " + aFetched.standardized_fp.fp_name),
                MacBadgeTone::Accent, true);
        }
        else
        {
            m_reuseBadge->SetBadge(
                Wx("新建封装: " + aFetched.standardized_fp.full_fpid),
                MacBadgeTone::Accent, true);
        }
    }

    char quoteBuf[256]{};
    if (aFetched.lcsc_price_cny > 0.0 && aFetched.lcsc_stock >= 0)
        std::snprintf(quoteBuf, sizeof(quoteBuf), "立创编号：%s  |  库存：%d  |  参考价：¥%.4f",
                      aFetched.lcsc_part.c_str(), aFetched.lcsc_stock, aFetched.lcsc_price_cny);
    else if (aFetched.lcsc_stock >= 0)
        std::snprintf(quoteBuf, sizeof(quoteBuf), "立创编号：%s  |  库存：%d",
                      aFetched.lcsc_part.c_str(), aFetched.lcsc_stock);
    else
        std::snprintf(quoteBuf, sizeof(quoteBuf), "立创编号：%s  |  品牌：%s",
                      aFetched.lcsc_part.c_str(), aFetched.manufacturer.c_str());
    if (m_commercialLbl) m_commercialLbl->SetLabel(Wx(quoteBuf));

    if (m_rawFpLbl)
    {
        std::string symNote;
        if (aFetched.reuse_builtin_symbol)
        {
            symNote = "  |  复用标准符号：" + aFetched.reused_symbol_lib_id;
        }
        else if (aFetched.used_original_lcsc_symbol)
        {
            symNote = "  |  1:1 立创官方符号 (" + std::to_string(aFetched.symbol_pin_count) + "脚";
            if (aFetched.symbol_unit_count > 1)
                symNote += " · " + std::to_string(aFetched.symbol_unit_count) + "单元";
            symNote += ")";
        }
        m_rawFpLbl->SetLabel(Wx("立创原封装名：" + aFetched.raw_footprint_name +
                                "\n入库目标：" + aFetched.standardized_fp.full_fpid + symNote));
    }
    if (m_stdFpCtrl) m_stdFpCtrl->ChangeValue(Wx(aFetched.standardized_fp.fp_name));
    if (m_stdSymCtrl) m_stdSymCtrl->ChangeValue(Wx(aFetched.standardized_symbol_name));
    if (m_catCtrl) m_catCtrl->ChangeValue(Wx(aFetched.category));
    if (m_valCtrl) m_valCtrl->ChangeValue(Wx(aFetched.value));
    if (m_mpnCtrl) m_mpnCtrl->ChangeValue(Wx(aFetched.mpn));
    if (m_specsCtrl) m_specsCtrl->ChangeValue(Wx(aFetched.specs));
    if (m_purchaseCtrl && m_purchaseCtrl->GetValue().IsEmpty())
        m_purchaseCtrl->ChangeValue(Wx(aFetched.purchase_url));

    if (m_commitBtn)
    {
        if (isImportedInSession(aFetched.lcsc_part))
            m_commitBtn->SetLabel(Wx("✓ 导入成功 (再次更新)"));
        else if (isCodeInLibrary(aFetched.lcsc_part))
            m_commitBtn->SetLabel(Wx("更新入库"));
        else
            m_commitBtn->SetLabel(Wx("一键导入统一库"));
    }
    Layout();
    setStatus(Wx("✓ 已完成拉取并按 Lixteen 统一规范转换，核对无误后点击「一键导入统一库」"));
}

void LIXTEEN_LCSC_IMPORT_DIALOG::onCommitImport()
{
    if (m_busy.load()) return;
    if (!m_host || !m_fetched.ok)
    {
        setStatus(Wx("请先拉取有效的立创器件"), true);
        return;
    }

    library::LcscFetchedComponent toSave = m_fetched;
    if (m_catCtrl && !m_catCtrl->GetValue().IsEmpty())
        toSave.category = library::NormalizePartCategory(Utf8(m_catCtrl->GetValue()));
    if (m_valCtrl && !m_valCtrl->GetValue().IsEmpty())
        toSave.value = Utf8(m_valCtrl->GetValue());
    if (m_mpnCtrl && !m_mpnCtrl->GetValue().IsEmpty())
        toSave.mpn = Utf8(m_mpnCtrl->GetValue());
    if (m_specsCtrl)
        toSave.specs = Utf8(m_specsCtrl->GetValue());

    library::LcscImportOptions opts;
    opts.download_3d                    = m_download3d;
    opts.reuse_existing_footprint       = m_reuseExistingFp;
    opts.reuse_only_standard_small_fp   = true;
    opts.preserve_original_lcsc_symbol  = true;
    opts.overwrite_existing_part        = true;
    if (m_stdFpCtrl)
    {
        const std::string fpEd = lixteen::util::TrimAscii(Utf8(m_stdFpCtrl->GetValue()));
        if (!fpEd.empty() && fpEd != toSave.standardized_fp.fp_name) opts.override_fp_name = fpEd;
    }
    if (m_stdSymCtrl)
    {
        const std::string symEd = lixteen::util::TrimAscii(Utf8(m_stdSymCtrl->GetValue()));
        if (!symEd.empty() && symEd != toSave.standardized_symbol_name && symEd != toSave.reused_symbol_lib_id)
        {
            opts.override_sym_name = symEd;
        }
    }
    if (m_purchaseCtrl) opts.extra_purchase_url = Utf8(m_purchaseCtrl->GetValue());

    const std::filesystem::path userLibRoot = m_host->GetUserLibraryRoot();
    const auto res = library::CommitLcscImportToLibrary(toSave, m_host->GetPartsDatabase(), userLibRoot, opts);
    if (!res.ok)
    {
        setStatus(Wx("入库失败：" + res.error), true);
        return;
    }

    if (!res.saved_sym_lib_path.empty())
    {
        const std::string symNick = res.saved_sym_lib_path.stem().string();
        m_host->RegisterUserLibraryTableEntry(symNick, res.saved_sym_lib_path, true);
        m_host->SyncAndBroadcastLibraryMutation(symNick, true, false);
    }
    if (!res.saved_mod_path.empty())
    {
        const auto prettyDir = res.saved_mod_path.parent_path();
        std::string fpNick   = prettyDir.filename().string();
        if (fpNick.ends_with(".pretty")) fpNick.resize(fpNick.size() - 7);
        m_host->RegisterUserLibraryTableEntry(fpNick, prettyDir, false);
        m_host->SyncAndBroadcastLibraryMutation(fpNick, false, false);
    }

    const auto lrc = library::AuditLibraryItemLrc(
        toSave.kicad_sym_entry, toSave.kicad_mod_text,
        toSave.standardized_fp.fp_name, toSave.category, {}, "lcsc");
    (void)m_host->GetPartsDatabase().SetPartVerifyStatus(
        res.part_id, lrc.recommended_verify_status, lrc.summary);
    m_host->RefreshAllPartsLibraryViews();

    m_importedPartId = res.part_id;
    m_importedFpFpid = res.footprint_fpid;
    m_didImport      = true;
    const std::string normCode = library::ExtractLcscCodeFromInput(toSave.lcsc_part);
    if (!normCode.empty()) m_importedSessionCodes.insert(normCode);

    if (m_importSuccessBadge)
    {
        const std::string bTxt = normCode.empty() ? "✓ 导入成功" : ("✓ 导入成功 · " + normCode);
        m_importSuccessBadge->SetBadge(Wx(bTxt), MacBadgeTone::Success, true);
        m_importSuccessBadge->Show();
    }
    if (m_commitBtn) m_commitBtn->SetLabel(Wx("✓ 导入成功 (再次更新)"));
    if (m_cancelBtn) m_cancelBtn->SetLabel(Wx("完成关闭"));
    if (m_hitsList) m_hitsList->Refresh(false);
    setStatus(Wx("✓ 已导入统一库：" + res.part_id + " (" + res.footprint_fpid + ")"), false, true);
    Layout();
}

bool LIXTEEN_LCSC_IMPORT_DIALOG::isImportedInSession(const std::string& aLcscCode) const
{
    const std::string norm = library::ExtractLcscCodeFromInput(aLcscCode);
    return !norm.empty() && m_importedSessionCodes.count(norm) > 0;
}

bool LIXTEEN_LCSC_IMPORT_DIALOG::isCodeInLibrary(const std::string& aLcscCode) const
{
    const std::string norm = library::ExtractLcscCodeFromInput(aLcscCode);
    if (norm.empty()) return false;
    if (m_importedSessionCodes.count(norm) > 0) return true;
    return m_host && m_host->GetPartsDatabase().FindPartByLcscOrMpn(norm) != nullptr;
}

bool LIXTEEN_LCSC_IMPORT_DIALOG::isBatchChecked(const std::string& aLcscCode) const
{
    const std::string norm = library::ExtractLcscCodeFromInput(aLcscCode);
    return !norm.empty() &&
           std::find(m_batchCheckedCodes.begin(), m_batchCheckedCodes.end(), norm) != m_batchCheckedCodes.end();
}

void LIXTEEN_LCSC_IMPORT_DIALOG::toggleBatchChecked(const std::string& aLcscCode)
{
    const std::string norm = library::ExtractLcscCodeFromInput(aLcscCode);
    if (norm.empty()) return;
    auto it = std::find(m_batchCheckedCodes.begin(), m_batchCheckedCodes.end(), norm);
    if (it == m_batchCheckedCodes.end()) m_batchCheckedCodes.push_back(norm);
    else m_batchCheckedCodes.erase(it);
    updateBatchToolbarUi();
}

void LIXTEEN_LCSC_IMPORT_DIALOG::updateBatchToolbarUi()
{
    const size_t n = m_batchCheckedCodes.size();
    const bool busy = m_busy.load();
    if (m_batchCountBadge)
    {
        m_batchCountBadge->SetBadge(Wx("已勾选 " + std::to_string(n) + " 项"),
                                    n > 0 ? MacBadgeTone::Accent : MacBadgeTone::Neutral, n > 0);
    }
    if (m_batchImportBtn)
    {
        m_batchImportBtn->SetLabel(Wx("一键批量导入勾选 (" + std::to_string(n) + ")"));
        m_batchImportBtn->Enable(!busy && n > 0);
    }
    if (m_batchClearBtn) m_batchClearBtn->Enable(!busy && n > 0);
    if (m_batchSelectAllBtn) m_batchSelectAllBtn->Enable(!busy && !m_searchItems.empty());
    if (m_hitsCard) m_hitsCard->Layout();
}

void LIXTEEN_LCSC_IMPORT_DIALOG::onBatchImportChecked()
{
    if (!m_host || m_busy.load() || m_batchCheckedCodes.empty() || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    joinWorker();
    m_uiAlive->cancel.store(false);
    m_busy.store(true);
    updateBatchToolbarUi();

    const std::vector<std::string> codes = m_batchCheckedCodes;
    const size_t                   total = codes.size();
    const auto*                    dbPtr = &m_host->GetPartsDatabase();
    const auto                     alive = m_uiAlive;
    library::LcscImportOptions     opts;
    opts.download_3d                    = m_download3d;
    opts.download_photo                 = true;
    opts.reuse_existing_footprint       = m_reuseExistingFp;
    opts.reuse_only_standard_small_fp   = true;
    opts.preserve_original_lcsc_symbol  = true;

    setStatus(Wx("开始批量导入 " + std::to_string(total) + " 个立创器件..."));

    m_worker = std::thread([this, alive, codes, total, dbPtr, opts]() {
        std::vector<std::pair<std::string, library::LcscFetchedComponent>> results;
        results.reserve(codes.size());

        for (size_t i = 0; i < codes.size(); ++i)
        {
            if (alive->IsCancelled()) return;
            const std::string& code = codes[i];
            PostToUiIfAlive(alive, this, [i, total, code](LIXTEEN_LCSC_IMPORT_DIALOG* self) {
                self->setStatus(Wx("正在批量拉取 (" + std::to_string(i + 1) + "/" +
                                   std::to_string(total) + "): " + code + " ..."));
            });
            library::LcscFetchedComponent fetched;
            try
            {
                fetched = library::FetchLcscComponentFull(code, dbPtr, opts);
            }
            catch (const std::exception& ex)
            {
                fetched.ok    = false;
                fetched.error = ex.what();
            }
            catch (...)
            {
                fetched.ok    = false;
                fetched.error = "拉取异常";
            }
            results.emplace_back(code, std::move(fetched));
        }

        if (alive->IsCancelled()) return;
        PostToUiIfAlive(alive, this, [results = std::move(results)](LIXTEEN_LCSC_IMPORT_DIALOG* self) {
            self->m_busy.store(false);
            if (!self->m_host) return;

            int  okCnt      = 0;
            int  failCnt    = 0;
            bool symTouched = false;
            bool fpTouched  = false;
            std::filesystem::path lastSymPath;
            std::filesystem::path lastFpDir;
            std::vector<std::string> importedCodes;

            library::LcscImportOptions commitOpts;
            commitOpts.download_3d                    = self->m_download3d;
            commitOpts.reuse_existing_footprint       = self->m_reuseExistingFp;
            commitOpts.reuse_only_standard_small_fp   = true;
            commitOpts.preserve_original_lcsc_symbol  = true;
            commitOpts.overwrite_existing_part        = true;

            for (const auto& [code, fetched] : results)
            {
                if (!fetched.ok) { ++failCnt; continue; }
                const auto lrc = library::AuditLibraryItemLrc(
                    fetched.kicad_sym_entry, fetched.kicad_mod_text,
                    fetched.standardized_fp.fp_name, fetched.category, {}, "lcsc");
                const auto res = library::CommitLcscImportToLibrary(
                    fetched, self->m_host->GetPartsDatabase(),
                    self->m_host->GetUserLibraryRoot(), commitOpts);
                if (!res.ok) { ++failCnt; continue; }
                if (!res.saved_sym_lib_path.empty()) { symTouched = true; lastSymPath = res.saved_sym_lib_path; }
                if (!res.saved_mod_path.empty()) { fpTouched = true; lastFpDir = res.saved_mod_path.parent_path(); }
                (void)self->m_host->GetPartsDatabase().SetPartVerifyStatus(
                    res.part_id, lrc.recommended_verify_status, lrc.summary);
                self->m_importedPartId = res.part_id;
                self->m_importedFpFpid = res.footprint_fpid;
                importedCodes.push_back(code);
                ++okCnt;
            }

            if (symTouched && !lastSymPath.empty())
            {
                self->m_host->RegisterUserLibraryTableEntry(std::string(library::kLxSymUser), lastSymPath, true);
                self->m_host->SyncAndBroadcastLibraryMutation(std::string(library::kLxSymUser), true, false);
            }
            if (fpTouched && !lastFpDir.empty())
            {
                self->m_host->RegisterUserLibraryTableEntry(std::string(library::kLxFpUser), lastFpDir, false);
                self->m_host->SyncAndBroadcastLibraryMutation(std::string(library::kLxFpUser), false, false);
            }
            if (okCnt > 0)
            {
                self->m_didImport = true;
                for (const auto& c : importedCodes)
                {
                    const std::string norm = library::ExtractLcscCodeFromInput(c);
                    if (!norm.empty()) self->m_importedSessionCodes.insert(norm);
                    self->m_batchCheckedCodes.erase(
                        std::remove(self->m_batchCheckedCodes.begin(), self->m_batchCheckedCodes.end(), c),
                        self->m_batchCheckedCodes.end());
                }
                self->m_host->RefreshAllPartsLibraryViews();
            }
            if (self->m_importSuccessBadge)
            {
                if (okCnt > 0)
                {
                    std::string bTxt = "✓ 导入成功 " + std::to_string(okCnt) + " 项";
                    if (failCnt > 0) bTxt += " · 失败 " + std::to_string(failCnt);
                    self->m_importSuccessBadge->SetBadge(
                        Wx(bTxt), failCnt > 0 ? MacBadgeTone::Warning : MacBadgeTone::Success, true);
                    self->m_importSuccessBadge->Show();
                }
                else
                {
                    self->m_importSuccessBadge->Hide();
                }
            }
            if (okCnt > 0 && self->m_cancelBtn) self->m_cancelBtn->SetLabel(Wx("完成关闭"));
            if (self->m_hitsList) self->m_hitsList->Refresh(false);
            self->updateBatchToolbarUi();

            std::string summary = "✓ 批量导入成功 " + std::to_string(okCnt) + " 项";
            if (failCnt > 0) summary += "，失败 " + std::to_string(failCnt) + " 项（未成功项保留勾选）";
            self->setStatus(Wx(summary), failCnt > 0, okCnt > 0 && failCnt == 0);
            self->Layout();
        });
    });
}

}  // namespace lixteen::wb
