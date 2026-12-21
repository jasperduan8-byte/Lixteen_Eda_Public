#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{
class PartsSidebarPanelImpl final : public LIXTEEN_PARTS_SIDEBAR_PANEL
{
public:
    PartsSidebarPanelImpl(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost)
        : LIXTEEN_PARTS_SIDEBAR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    {
        auto* root = new wxBoxSizer(wxVERTICAL);

        // 1. Top Search + Clear Button + Detach Floating Window Button
        auto* topRow = new wxBoxSizer(wxHORIZONTAL);
        m_searchCard = new MacCardPanel(this, 7);
        auto* scSz   = new wxBoxSizer(wxHORIZONTAL);
        m_searchIcon = new MacSearchIcon(m_searchCard, m_dark, 12, 1.5);
        scSz->Add(m_searchIcon, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(6));

        m_searchDebounceTimer.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            if (!IsBeingDeleted())
                rebuildList();
        }, m_searchDebounceTimer.GetId());

        m_searchCtrl = new wxTextCtrl(m_searchCard, wxID_ANY, wxEmptyString,
                                      wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_searchCtrl->SetHint(wxString::FromUTF8("搜器件 / 封装 / LCSC..."));
        m_searchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            m_query = SafeUtf8(m_searchCtrl->GetValue());
            if (m_clearSearchBtn) m_clearSearchBtn->Show(!m_query.empty());
            m_searchCard->Layout();
            m_searchDebounceTimer.StartOnce(120);
        });
        scSz->Add(m_searchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, FromDIP(4));

        m_clearSearchBtn = new MacToolbarButton(m_searchCard, wxID_ANY, wxString::FromUTF8("×"),
                                                MacIconId::None, MacButtonVariant::Ghost);
        m_clearSearchBtn->SetMinHeightDip(18);
        m_clearSearchBtn->SetToolTip(wxString::FromUTF8("清空搜索"));
        m_clearSearchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_searchDebounceTimer.Stop();
            m_query.clear();
            if (m_searchCtrl) m_searchCtrl->ChangeValue(wxEmptyString);
            m_clearSearchBtn->Hide();
            m_searchCard->Layout();
            rebuildList();
        });
        m_clearSearchBtn->Hide();
        scSz->Add(m_clearSearchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));
        m_searchCard->SetSizer(scSz);
        topRow->Add(m_searchCard, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        m_detachBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("分离窗口"),
                                           MacIconId::PcbBoard, MacButtonVariant::Capsule);
        m_detachBtn->SetMinHeightDip(26);
        m_detachBtn->SetToolTip(wxString::FromUTF8("打开独立元件库管理窗口"));
        m_detachBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_host) m_host->DetachPartsLibraryWindow("parts", m_category, m_query);
        });
        topRow->Add(m_detachBtn, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(7));

        // 2. Cascading Category / Sub-Category / Package compact dropdown bar
        auto* filterRow = new wxBoxSizer(wxHORIZONTAL);
        m_catBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("分类: 全部"),
                                        MacIconId::None, MacButtonVariant::Capsule);
        m_catBtn->SetHasDropdown(true);
        m_catBtn->SetMinHeightDip(22);
        m_catBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openCategoryMenu(); });
        filterRow->Add(m_catBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_subBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("子类: 全部"),
                                        MacIconId::None, MacButtonVariant::Capsule);
        m_subBtn->SetHasDropdown(true);
        m_subBtn->SetMinHeightDip(22);
        m_subBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openSubCategoryMenu(); });
        filterRow->Add(m_subBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_pkgBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("封装"),
                                        MacIconId::None, MacButtonVariant::Capsule);
        m_pkgBtn->SetHasDropdown(true);
        m_pkgBtn->SetMinHeightDip(22);
        m_pkgBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openPackageMenu(); });
        filterRow->Add(m_pkgBtn, 0, wxALIGN_CENTER_VERTICAL);
        filterRow->AddStretchSpacer(1);

        m_countLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("0 项"));
        LixteenSetWindowFontRole(m_countLbl, LIXTEEN_FONT_ROLE::BADGE_MICRO);
        filterRow->Add(m_countLbl, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(filterRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));

        // 3. Clean Scannable Virtual List (Double-click = immediate placement)
        m_listCard = new MacCardPanel(this, 8);
        auto* lcSz = new wxBoxSizer(wxVERTICAL);
        m_listBox  = new SidebarPartsList(this, m_listCard);
        lcSz->Add(m_listBox, 1, wxEXPAND | wxALL, FromDIP(2));
        m_listCard->SetSizer(lcSz);
        root->Add(m_listCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        // 4. Collapsible "▾ 详情与模型" Section (Full-width Stacked Symbol + 2D/3D Footprint — zero badge overlap!)
        m_detailsBody = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        auto* detSz   = new wxBoxSizer(wxVERTICAL);

        m_symPreview = new PartSymbolPreviewCanvas(m_detailsBody, 82, m_dark, true);
        detSz->Add(m_symPreview, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        m_fpPreview = new FootprintPreviewCanvas(m_detailsBody, 114, m_dark, true);
        detSz->Add(m_fpPreview, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        m_specCard  = new MacCardPanel(m_detailsBody, 8);
        auto* spSz  = new wxBoxSizer(wxVERTICAL);
        m_specPanel = new StructuredSpecPanel(m_specCard, m_dark, true);
        m_specPanel->SetMinSize(FromDIP(wxSize(180, 74)));
        spSz->Add(m_specPanel, 1, wxEXPAND | wxALL, FromDIP(4));
        m_specCard->SetSizer(spSz);
        detSz->Add(m_specCard, 0, wxEXPAND);
        m_detailsBody->SetSizer(detSz);

        m_detailsHdr = new InspectorSectionHeader(
            this, "详情与模型预览", m_dark, true,
            [this](bool aExp) {
                wxWindowUpdateLocker lock(this);
                if (m_detailsBody) m_detailsBody->Show(aExp);
                Layout();
            });
        root->Add(m_detailsHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
        root->Add(m_detailsBody, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));

        // 5. Concise Placement & LCSC Action Bar ("放置到原理图")
        auto* actRow = new wxBoxSizer(wxHORIZONTAL);
        m_placeBtn   = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("放置到原理图"),
                                            MacIconId::PlaceComponent, MacButtonVariant::PrimaryAccent);
        m_placeBtn->SetMinHeightDip(28);
        m_placeBtn->SetToolTip(wxString::FromUTF8("将选中器件放置到当前原理图"));
        m_placeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { placeSelectedPart(); });
        actRow->Add(m_placeBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        m_lcscBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("立创商城"),
                                         MacIconId::SmartImport, MacButtonVariant::Capsule);
        m_lcscBtn->SetMinHeightDip(28);
        m_lcscBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host) return;
            LIXTEEN_LCSC_BROWSER_DIALOG dlg(this, m_host, m_query);
            dlg.ShowModal();
            if (dlg.DidMutateLibrary()) RefreshLibrary();
        });
        actRow->Add(m_lcscBtn, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(actRow, 0, wxEXPAND | wxALL, FromDIP(7));

        SetSizer(root);
        Bind(wxEVT_SHOW, [this](wxShowEvent& aEvt) {
            if (aEvt.IsShown() && !m_initialLoaded)
            {
                m_initialLoaded = true;
                rebuildList();
            }
            aEvt.Skip();
        });
        ApplyTheme(m_dark);
    }

    void SetFilter(const std::string& aCategory, const std::string& aQuery) override
    {
        m_initialLoaded = true;
        m_category = aCategory;
        m_subCat.clear();
        m_pkgFilter.clear();
        m_query = aQuery;
        if (m_searchCtrl) m_searchCtrl->ChangeValue(wxString::FromUTF8(aQuery));
        if (m_clearSearchBtn) m_clearSearchBtn->Show(!aQuery.empty());
        syncFilterButtonLabels();
        rebuildList();
    }

    void RefreshLibrary() override
    {
        m_initialLoaded = true;
        rebuildList();
    }

    void SetView3D(bool aEnable3D) override
    {
        if (m_fpPreview) m_fpPreview->SetView3D(aEnable3D);
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const MacThemePalette pal = GetMacPalette(aDark);
        SetBackgroundColour(pal.chromeBg);

        if (m_searchCard) m_searchCard->SetCardColours(pal.surfaceBg, pal.btnCapsuleBorder);
        if (m_searchIcon) m_searchIcon->ApplyTheme(aDark);
        if (m_searchCtrl)
        {
            m_searchCtrl->SetBackgroundColour(pal.surfaceBg);
            m_searchCtrl->SetForegroundColour(pal.textPrimary);
        }
        if (m_clearSearchBtn)
        {
            m_clearSearchBtn->SetBackgroundColour(pal.surfaceBg);
            m_clearSearchBtn->ApplyTheme(aDark);
        }
        if (m_listCard) m_listCard->SetCardColours(pal.surfaceBg, pal.hairline);
        if (m_detailsHdr) m_detailsHdr->ApplyTheme(aDark);
        if (m_detailsBody) m_detailsBody->SetBackgroundColour(pal.chromeBg);
        if (m_specCard) m_specCard->SetCardColours(pal.surfaceBg, pal.hairline);
        if (m_listBox) m_listBox->ApplyTheme(aDark);
        if (m_symPreview) m_symPreview->ApplyTheme(aDark);
        if (m_fpPreview) m_fpPreview->ApplyTheme(aDark);
        if (m_specPanel) m_specPanel->ApplyTheme(aDark);
        if (m_countLbl)
        {
            m_countLbl->SetBackgroundColour(pal.chromeBg);
            m_countLbl->SetForegroundColour(pal.textSecondary);
        }

        for (MacToolbarButton* b : {m_detachBtn, m_catBtn, m_subBtn, m_pkgBtn, m_placeBtn, m_lcscBtn})
        {
            if (b)
            {
                b->SetBackgroundColour(pal.chromeBg);
                b->ApplyTheme(aDark);
            }
        }
        Refresh(false);
    }

private:
    class SidebarPartsList : public wxVListBox
    {
    public:
        SidebarPartsList(PartsSidebarPanelImpl* aOwner, wxWindow* aParent)
            : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
            , m_owner(aOwner)
        {
            ApplyTheme(aOwner->m_dark);
            Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
                if (m_owner) m_owner->updateSelectionPreview();
            });
            Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& aEvt) {
                const int hit = VirtualHitTest(aEvt.GetPosition().y);
                if (hit != wxNOT_FOUND && m_owner)
                {
                    SetSelection(hit);
                    m_owner->updateSelectionPreview();
                    m_owner->placeSelectedPart();
                }
            });
        }

        void RefreshCount()
        {
            SetItemCount(m_owner ? m_owner->m_filtered.size() : 0);
            Refresh(false);
        }

        void ApplyTheme(bool aDark)
        {
            const MacThemePalette pal = GetMacPalette(aDark);
            SetBackgroundColour(pal.surfaceBg);
            SetSelectionBackground(pal.accentSoftBg);
            Refresh(false);
        }

    protected:
        wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(56)); }

        void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override
        {
            if (!m_owner) return;
            const MacThemePalette pal = GetMacPalette(m_owner->m_dark);
            aDc.SetBrush(wxBrush(pal.surfaceBg));
            aDc.SetPen(*wxTRANSPARENT_PEN);
            aDc.DrawRectangle(aRect);
            if (IsSelected(aN))
            {
                if (std::unique_ptr<wxGraphicsContext> gc{wxGraphicsContext::CreateFromUnknownDC(aDc)})
                {
                    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                    gc->SetBrush(wxBrush(pal.accentSoftBg));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(aRect.x + FromDIP(4), aRect.y + FromDIP(2),
                                             (std::max)(4, aRect.width - FromDIP(8)),
                                             (std::max)(4, aRect.height - FromDIP(4)),
                                             FromDIP(7));
                }
            }
            else
            {
                aDc.SetPen(wxPen(pal.hairline, 1));
                aDc.DrawLine(aRect.x + FromDIP(10), aRect.GetBottom(),
                             aRect.GetRight() - FromDIP(10), aRect.GetBottom());
            }
        }

        void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override
        {
            if (!m_owner || aN >= m_owner->m_filtered.size()) return;
            const auto&           p   = m_owner->m_filtered[aN];
            const MacThemePalette pal = GetMacPalette(m_owner->m_dark);

            const wxFont titleFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_SEMIBOLD);
            const wxFont badgeFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);
            const wxFont subFont   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);

            const int padX   = FromDIP(10);
            const int row1Y  = aRect.y + FromDIP(6);
            int       tH     = 0;
            {
                aDc.SetFont(titleFont);
                int tw = 0;
                aDc.GetTextExtent(wxS("Ag"), &tw, &tH);
            }
            const int row2Y  = row1Y + tH + FromDIP(5);
            const int pillH  = FromDIP(LixteenScaleUiDip(16));

            // Pre-measure badges with native GDI
            int lcscW = 0, lcscH = 0, lcscPillW = 0, lcscX = aRect.GetRight() - padX;
            wxString lcscTxt;
            wxColour lcscBg, lcscFg;
            if (!p.lcsc_part.empty())
            {
                const bool isBasic = (LowerAscii(p.jlcpcb_class) == "basic");
                lcscBg = isBasic ? (m_owner->m_dark ? wxColour(18, 56, 36) : wxColour(220, 252, 231))
                                 : (m_owner->m_dark ? wxColour(64, 46, 18) : wxColour(254, 243, 199));
                lcscFg = isBasic ? pal.statusGreen : pal.statusAmber;
                lcscTxt = wxString::FromUTF8(p.lcsc_part);
                aDc.SetFont(badgeFont);
                aDc.GetTextExtent(lcscTxt, &lcscW, &lcscH);
                lcscPillW = lcscW + FromDIP(12);
                lcscX     = aRect.GetRight() - padX - lcscPillW;
            }

            const std::string pkgRaw = p.package_code.empty() ? p.footprint_id : p.package_code;
            wxString pkgTxt;
            int pkgW = 0, pkgH = 0, pkgPillW = 0;
            if (!pkgRaw.empty())
            {
                pkgTxt = wxString::FromUTF8(pkgRaw);
                aDc.SetFont(badgeFont);
                aDc.GetTextExtent(pkgTxt, &pkgW, &pkgH);
                pkgPillW = pkgW + FromDIP(10);
            }

            // 1. Draw rounded badge backgrounds via GC
            {
                std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
                if (gc)
                {
                    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                    if (lcscPillW > 0)
                    {
                        const double ly = row1Y + (tH - pillH) * 0.5;
                        gc->SetBrush(wxBrush(lcscBg));
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->DrawRoundedRectangle(lcscX, ly, lcscPillW, pillH, FromDIP(5));
                    }
                    if (pkgPillW > 0)
                    {
                        gc->SetBrush(wxBrush(pal.btnCapsuleBg));
                        gc->SetPen(wxPen(pal.btnCapsuleBorder, 1.0));
                        gc->DrawRoundedRectangle(aRect.x + padX + 0.5, row2Y + 0.5,
                                                 pkgPillW - 1.0, pillH - 1.0, FromDIP(4));
                    }
                }
            }

            // 2. Draw crisp native rounded GDI text with graceful end-ellipsis (zero right-edge clipping)
            aDc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
            if (lcscPillW > 0)
            {
                aDc.SetFont(badgeFont);
                aDc.SetTextForeground(lcscFg);
                const int ly = row1Y + (tH - pillH) / 2;
                aDc.DrawText(lcscTxt, lcscX + (lcscPillW - lcscW) / 2, ly + (pillH - lcscH) / 2);
            }

            aDc.SetFont(titleFont);
            aDc.SetTextForeground(pal.textPrimary);
            const int titleMaxW = (std::max)(24, (lcscPillW > 0 ? lcscX : aRect.GetRight()) - (aRect.x + padX) - FromDIP(8));
            const wxString titleDraw = wxControl::Ellipsize(
                wxString::FromUTF8(FormatCleanPartDisplayName(p)), aDc, wxELLIPSIZE_END, titleMaxW);
            aDc.DrawText(titleDraw, aRect.x + padX, row1Y);

            int subX = aRect.x + padX;
            if (pkgPillW > 0)
            {
                aDc.SetFont(badgeFont);
                aDc.SetTextForeground(pal.accentSoftFg);
                aDc.DrawText(pkgTxt, subX + (pkgPillW - pkgW) / 2, row2Y + (pillH - pkgH) / 2);
                subX += pkgPillW + FromDIP(6);
            }

            aDc.SetFont(subFont);
            aDc.SetTextForeground(pal.textSecondary);
            const int subMaxW = (std::max)(20, aRect.GetRight() - padX - subX);
            const wxString subDraw = wxControl::Ellipsize(
                wxString::FromUTF8(FormatCleanPartSubtitle(p)), aDc, wxELLIPSIZE_END, subMaxW);
            int stw = 0, sth = 0;
            aDc.GetTextExtent(subDraw, &stw, &sth);
            aDc.DrawText(subDraw, subX, row2Y + (pillH - sth) / 2);
        }

    private:
        PartsSidebarPanelImpl* m_owner = nullptr;
    };

    void syncFilterButtonLabels()
    {
        std::string catLbl = "全部";
        if (!m_category.empty() && m_host)
        {
            if (auto c = m_host->GetPartsDatabase().FindCategory(m_category)) catLbl = c->display_name;
            else catLbl = m_category;
        }
        if (m_catBtn)
        {
            m_catBtn->SetLabel(wxString::FromUTF8("分类: " + catLbl));
            m_catBtn->SetActive(!m_category.empty());
        }

        std::string subLbl = "全部";
        if (!m_subCat.empty() && m_host)
        {
            if (auto sc = m_host->GetPartsDatabase().FindCategory(m_subCat)) subLbl = sc->display_name;
            else subLbl = m_subCat;
        }
        if (m_subBtn)
        {
            m_subBtn->SetLabel(wxString::FromUTF8("子类: " + subLbl));
            m_subBtn->SetActive(!m_subCat.empty());
        }

        const std::string pkgLbl = m_pkgFilter.empty() ? "封装" : m_pkgFilter;
        if (m_pkgBtn)
        {
            m_pkgBtn->SetLabel(wxString::FromUTF8(pkgLbl));
            m_pkgBtn->SetActive(!m_pkgFilter.empty());
        }
        Layout();
    }

    void openCategoryMenu()
    {
        if (!m_host || !m_catBtn) return;
        std::vector<LixteenMenuEntry> items;
        auto addChoice = [&](const std::string& code, const std::string& label) {
            LixteenMenuEntry e;
            e.label     = wxString::FromUTF8(label);
            e.checkable = true;
            e.radio     = true;
            e.checked   = (m_category == code);
            e.action    = [this, code]() {
                m_category = code;
                m_subCat.clear();
                m_pkgFilter.clear();
                syncFilterButtonLabels();
                rebuildList();
            };
            items.push_back(std::move(e));
        };
        addChoice("", "全部大类");
        for (const auto& c : m_host->GetPartsDatabase().ListCategories())
        {
            if (c.parent_code.empty()) addChoice(c.code, c.display_name);
        }
        ShowLixteenPopupMenu(m_catBtn, items, wxPoint(0, m_catBtn->GetSize().y + 2));
    }

    void openSubCategoryMenu()
    {
        if (!m_host || !m_subBtn) return;
        std::vector<LixteenMenuEntry> items;
        auto addChoice = [&](const std::string& code, const std::string& label) {
            LixteenMenuEntry e;
            e.label     = wxString::FromUTF8(label);
            e.checkable = true;
            e.radio     = true;
            e.checked   = (m_subCat == code);
            e.action    = [this, code]() {
                m_subCat = code;
                syncFilterButtonLabels();
                rebuildList();
            };
            items.push_back(std::move(e));
        };
        addChoice("", "全部子类");
        if (!m_category.empty())
        {
            for (const auto& c : m_host->GetPartsDatabase().ListCategories())
            {
                if (c.parent_code == m_category) addChoice(c.code, c.display_name);
            }
        }
        ShowLixteenPopupMenu(m_subBtn, items, wxPoint(0, m_subBtn->GetSize().y + 2));
    }

    void openPackageMenu()
    {
        if (!m_host || !m_pkgBtn) return;
        library::PartFilterQuery scopeQ;
        scopeQ.category     = m_subCat.empty() ? m_category : m_subCat;
        scopeQ.search_query = m_query;
        std::vector<LixteenMenuEntry> items;
        auto addChoice = [&](const std::string& val, const std::string& label, const std::string& hint) {
            LixteenMenuEntry e;
            e.label        = wxString::FromUTF8(label);
            e.shortcutHint = wxString::FromUTF8(hint);
            e.checkable    = true;
            e.radio        = true;
            e.checked      = (m_pkgFilter == val);
            e.action       = [this, val]() {
                m_pkgFilter = val;
                syncFilterButtonLabels();
                rebuildList();
            };
            items.push_back(std::move(e));
        };
        addChoice("", "全部封装", "");
        for (const auto& fg : m_host->GetPartsDatabase().ComputePartFacets(scopeQ))
        {
            if (fg.key == "package")
            {
                for (const auto& opt : fg.options) addChoice(opt.value, opt.label, std::to_string(opt.count));
                break;
            }
        }
        ShowLixteenPopupMenu(m_pkgBtn, items, wxPoint(0, m_pkgBtn->GetSize().y + 2));
    }

    void rebuildList()
    {
        if (!m_host) return;
        library::PartFilterQuery q;
        q.search_query = m_query;
        q.category     = m_subCat.empty() ? m_category : m_subCat;
        q.package_code = m_pkgFilter;
        m_filtered     = m_host->GetPartsDatabase().QueryParts(q);

        if (m_countLbl) m_countLbl->SetLabel(wxString::FromUTF8(std::to_string(m_filtered.size()) + " 项"));
        if (m_listBox)
        {
            m_listBox->RefreshCount();
            m_listBox->SetSelection(m_filtered.empty() ? wxNOT_FOUND : 0);
        }
        updateSelectionPreview();
    }

    void updateSelectionPreview()
    {
        if (!m_host || !m_listBox) return;
        const int sel = m_listBox->GetSelection();
        if (sel < 0 || static_cast<size_t>(sel) >= m_filtered.size())
        {
            m_selectedPartId.clear();
            if (m_symPreview) m_symPreview->SetPartSymbol(nullptr, 1);
            if (m_fpPreview)
            {
                m_fpPreview->SetData(nullptr, library::FootprintPreviewGeometry{});
                m_fpPreview->SetPartContext(nullptr);
            }
            if (m_specPanel) m_specPanel->SetPart(nullptr, nullptr);
            return;
        }
        const auto&       p       = m_filtered[static_cast<size_t>(sel)];
        m_selectedPartId          = p.part_id;
        auto&             db      = m_host->GetPartsDatabase();
        const auto*       fp      = db.FindFootprint(p.footprint_id);
        const auto        geom    = db.GetFootprintPreview(p.footprint_id);
        const std::string symPath = m_host->ResolveGlobalSymbolLibPath(p.symbol_lib_id);
        m_selectedMaxUnits        = m_symPreview ? m_symPreview->SetPartSymbol(&p, 1, symPath) : 1;
        if (m_fpPreview)
        {
            m_fpPreview->SetPartContext(&p);
            m_fpPreview->SetData(fp, geom);
        }
        if (m_specPanel) m_specPanel->SetPart(&p, fp);
        if (m_placeBtn)
        {
            m_placeBtn->SetLabel(wxString::FromUTF8(
                m_selectedMaxUnits > 1
                    ? ("放置全部分区 (A~" + std::string(1, static_cast<char>('A' + m_selectedMaxUnits - 1)) + ")")
                    : "放置到原理图"));
        }
    }

    void placeSelectedPart()
    {
        if (!m_host || m_selectedPartId.empty()) return;
        m_host->PlaceDatabasePartInSchematic(m_selectedPartId, false, 1, m_selectedMaxUnits > 1, false);
    }

    LIXTEEN_WORKBENCH_HOST*          m_host             = nullptr;
    bool                             m_dark             = true;
    bool                             m_initialLoaded    = false;
    int                              m_selectedMaxUnits = 1;
    std::string                      m_query;
    std::string                      m_category;
    std::string                      m_subCat;
    std::string                      m_pkgFilter;
    std::string                      m_selectedPartId;
    std::vector<library::PartRecord> m_filtered;

    MacCardPanel*            m_searchCard     = nullptr;
    MacSearchIcon*           m_searchIcon     = nullptr;
    wxTextCtrl*              m_searchCtrl     = nullptr;
    MacToolbarButton*        m_clearSearchBtn = nullptr;
    MacToolbarButton*        m_detachBtn      = nullptr;
    MacToolbarButton*        m_catBtn         = nullptr;
    MacToolbarButton*        m_subBtn         = nullptr;
    MacToolbarButton*        m_pkgBtn         = nullptr;
    wxStaticText*            m_countLbl       = nullptr;
    MacCardPanel*            m_listCard       = nullptr;
    SidebarPartsList*        m_listBox        = nullptr;
    InspectorSectionHeader*  m_detailsHdr     = nullptr;
    wxPanel*                 m_detailsBody    = nullptr;
    PartSymbolPreviewCanvas* m_symPreview     = nullptr;
    FootprintPreviewCanvas*  m_fpPreview      = nullptr;
    MacCardPanel*            m_specCard       = nullptr;
    StructuredSpecPanel*     m_specPanel      = nullptr;
    MacToolbarButton*        m_placeBtn       = nullptr;
    MacToolbarButton*        m_lcscBtn        = nullptr;
    wxTimer                  m_searchDebounceTimer;
};

}  // namespace

LIXTEEN_PARTS_SIDEBAR_PANEL* CreatePartsSidebarPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost)
{
    return new PartsSidebarPanelImpl(aParent, aHost);
}

}  // namespace lixteen::wb
