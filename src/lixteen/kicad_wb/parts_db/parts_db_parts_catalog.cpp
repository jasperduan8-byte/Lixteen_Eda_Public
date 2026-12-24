#include "kicad_wb/parts_db/parts_db_internal.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"

#include <cstring>

namespace lixteen::wb
{
using namespace lixteen::wb::parts_db_detail;

// ============================================================================
// Programmatic Filter Helpers (Autotest + Host Compatibility)
// ============================================================================
void LIXTEEN_PARTS_DB_DIALOG::SetFootprintFilter(const std::string& aMount,
                                                 const std::string& aFamily,
                                                 int                aPinBucketMin,
                                                 int                aPinBucketMax,
                                                 double             aPitchMm,
                                                 const std::string& aQuery)
{
    m_pendingSearchMask &= ~1u;
    if (m_pendingSearchMask == 0) m_searchDebounceTimer.Stop();
    m_fpMount   = aMount;
    m_fpFamily  = aFamily;
    m_fpPinMin  = aPinBucketMin;
    m_fpPinMax  = aPinBucketMax;
    m_fpPitchMm = aPitchMm;
    m_fpQuery   = aQuery;
    if (m_fpSearchCtrl) m_fpSearchCtrl->ChangeValue(Wx(aQuery));
    if (m_fpMountSeg) m_fpMountSeg->SetSelectedIndex(aMount == "SMD" ? 1 : (aMount == "THT" ? 2 : 0));
    rebuildFootprintDynamicFacets();
    rebuildFootprintList();
}

void LIXTEEN_PARTS_DB_DIALOG::SetPartFilter(const std::string& aCategory,
                                            bool               aBasicOnly,
                                            const std::string& aQuery)
{
    m_pendingSearchMask &= ~2u;
    if (m_pendingSearchMask == 0) m_searchDebounceTimer.Stop();
    m_partsTabPopulated = true;
    m_partCategory      = aCategory;
    m_partBasicOnly     = aBasicOnly;
    m_partSourceMode    = aBasicOnly ? 1 : 0;
    m_partFavOnly       = false;
    m_partQuery         = aQuery;
    m_partPackageFilter.clear();
    m_partValueFilter.clear();
    m_partVinFilter.clear();
    m_partVoutFilter.clear();
    m_partExtraFacets.clear();
    if (m_partSearchCtrl) m_partSearchCtrl->ChangeValue(Wx(aQuery));
    rebuildCategoryTree();
    rebuildDynamicCategoryFilters();
    rebuildPartList();
}

void LIXTEEN_PARTS_DB_DIALOG::SetPartFootprintView3D(bool aEnable3D)
{
    if (m_partPreview) m_partPreview->SetView3D(aEnable3D);
    if (m_fpPreview) m_fpPreview->SetView3D(aEnable3D);
}

void LIXTEEN_PARTS_DB_DIALOG::SetPartEditMode(bool aEditMode)
{
    m_partEditMode = aEditMode;
    updatePartInspectorEditMode();
}

void LIXTEEN_PARTS_DB_DIALOG::RefreshDatabaseViews()
{
    m_searchDebounceTimer.Stop();
    m_pendingSearchMask = 0;
    // Mark inactive tabs dirty so they populate lazily on demand instead of synchronously
    // rebuilding all 4 tabs (+ schematic IPC query) in a 1.6-second UI-thread stall!
    m_fpTabPopulated    = false;
    m_symTabPopulated   = false;
    m_partsTabPopulated = false;
    m_schTabPopulated   = false;
    ensureActiveTabPopulated();
    updateActiveTabLayout();
}

// ============================================================================
// Parts Library: Dynamic Data-Driven Facets & List & Inspector & AVL
// ============================================================================
void LIXTEEN_PARTS_DB_DIALOG::rebuildDynamicCategoryFilters()
{
    if (!m_host || !m_dynFilterPanel || !m_dynFilterSizer) return;

    constexpr std::size_t kMaxPartDynFacets = 12;
    const MacThemePalette pal               = GetMacPalette(m_dark);

    wxWindowUpdateLocker locker(m_dynFilterPanel);
    bool                 layoutDirty = false;

    auto resolvePartFacetState = [&](const library::FacetGroup& fg,
                                     std::string&               outDisp,
                                     std::string&               outRawVal) -> bool {
        outDisp.clear();
        outRawVal.clear();
        if (fg.key == "package" && !m_partPackageFilter.empty())
        {
            outDisp = outRawVal = m_partPackageFilter;
            return true;
        }
        if (fg.key == "spec_tag" && !m_partSpecTag.empty())
        {
            outDisp = outRawVal = m_partSpecTag;
            return true;
        }
        if (fg.key == "vin" && !m_partVinFilter.empty())
        {
            outDisp = outRawVal = m_partVinFilter;
            return true;
        }
        if (fg.key == "vout" && !m_partVoutFilter.empty())
        {
            outDisp = outRawVal = m_partVoutFilter;
            return true;
        }
        if (fg.key == "verify_status" && !m_partVerifyFilter.empty())
        {
            outDisp   = VerifyStatusLabel(m_partVerifyFilter);
            outRawVal = m_partVerifyFilter;
            return true;
        }
        if (fg.key == "voltage_v" && m_partMinVoltageV > 0.0)
        {
            outDisp = "≥" + FormatMm(m_partMinVoltageV) + "V";
            return true;
        }
        if (fg.key == "current_a" && m_partMinCurrentA > 0.0)
        {
            outDisp = "≥" + FormatMm(m_partMinCurrentA) + "A";
            return true;
        }
        if (fg.key == "dcr_mohm" && m_partMaxDcrMohm > 0.0)
        {
            outDisp = "≤" + FormatMm(m_partMaxDcrMohm) + "mΩ";
            return true;
        }
        if (fg.key == "efficiency_pct" && m_partMinEffPct > 0.0)
        {
            outDisp = "≥" + FormatMm(m_partMinEffPct) + "%";
            return true;
        }
        if (fg.key == "tolerance_pct" && m_partMaxTolPct > 0.0)
        {
            outDisp = "≤" + FormatMm(m_partMaxTolPct) + "%";
            return true;
        }
        if (fg.key == "temp_max_c" && m_partMinTempC > 0)
        {
            outDisp = "≥" + std::to_string(m_partMinTempC) + "°C";
            return true;
        }
        if (fg.key == "ripple_mv" && m_partMaxRippleMv > 0.0)
        {
            outDisp = "≤" + FormatMm(m_partMaxRippleMv) + "mV";
            return true;
        }
        if (fg.key == "height_mm" && m_partMaxHeightMm > 0.0)
        {
            outDisp = "≤" + FormatMm(m_partMaxHeightMm) + "mm";
            return true;
        }
        if (fg.key.rfind("extra:", 0) == 0)
        {
            const std::string ek = fg.key.substr(6);
            if (auto it = m_partExtraFacets.find(ek); it != m_partExtraFacets.end() && !it->second.empty())
            {
                outDisp = outRawVal = it->second;
                return true;
            }
        }
        return false;
    };

    // Allocate persistent facet button pool + fixed tail controls once (zero HWND churn on search!)
    if (!m_partSourceBtn)
    {
        layoutDirty = true;

        m_partDynFacetBtns.clear();
        m_partDynFacetBtns.reserve(kMaxPartDynFacets);
        for (std::size_t slotIdx = 0; slotIdx < kMaxPartDynFacets; ++slotIdx)
        {
            auto* btn = new MacToolbarButton(m_dynFilterPanel, wxID_ANY, wxEmptyString,
                                             MacIconId::None, MacButtonVariant::Capsule);
            btn->SetHasDropdown(true);
            btn->SetMinHeightDip(22);
            btn->Hide();
            wxWeakRef<MacToolbarButton> weakBtn(btn);
            btn->Bind(wxEVT_BUTTON, [this, weakBtn, slotIdx](wxCommandEvent&) {
                if (!weakBtn || IsBeingDeleted() || slotIdx >= m_partActiveFacets.size()) return;
                const auto  fg = m_partActiveFacets[slotIdx];
                std::string curDisp;
                std::string curRawVal;
                bool        isAct = false;
                if (fg.key == "package" && !m_partPackageFilter.empty()) { curRawVal = m_partPackageFilter; isAct = true; }
                else if (fg.key == "spec_tag" && !m_partSpecTag.empty()) { curRawVal = m_partSpecTag; isAct = true; }
                else if (fg.key == "vin" && !m_partVinFilter.empty()) { curRawVal = m_partVinFilter; isAct = true; }
                else if (fg.key == "vout" && !m_partVoutFilter.empty()) { curRawVal = m_partVoutFilter; isAct = true; }
                else if (fg.key == "verify_status" && !m_partVerifyFilter.empty()) { curRawVal = m_partVerifyFilter; isAct = true; }
                else if (fg.key == "voltage_v" && m_partMinVoltageV > 0.0) isAct = true;
                else if (fg.key == "current_a" && m_partMinCurrentA > 0.0) isAct = true;
                else if (fg.key == "dcr_mohm" && m_partMaxDcrMohm > 0.0) isAct = true;
                else if (fg.key == "efficiency_pct" && m_partMinEffPct > 0.0) isAct = true;
                else if (fg.key == "tolerance_pct" && m_partMaxTolPct > 0.0) isAct = true;
                else if (fg.key == "temp_max_c" && m_partMinTempC > 0) isAct = true;
                else if (fg.key == "ripple_mv" && m_partMaxRippleMv > 0.0) isAct = true;
                else if (fg.key == "height_mm" && m_partMaxHeightMm > 0.0) isAct = true;
                else if (fg.key.rfind("extra:", 0) == 0)
                {
                    const std::string ek = fg.key.substr(6);
                    if (auto it = m_partExtraFacets.find(ek); it != m_partExtraFacets.end() && !it->second.empty())
                    {
                        curRawVal = it->second;
                        isAct     = true;
                    }
                }
                (void)curDisp;

                std::vector<LixteenMenuEntry> items;
                auto applyVal = [this, key = fg.key](const std::string& chosenVal) {
                    if (key == "package") m_partPackageFilter = chosenVal;
                    else if (key == "spec_tag") m_partSpecTag = chosenVal;
                    else if (key == "vin") m_partVinFilter = chosenVal;
                    else if (key == "vout") m_partVoutFilter = chosenVal;
                    else if (key == "verify_status") m_partVerifyFilter = chosenVal;
                    else if (key == "voltage_v") m_partMinVoltageV = chosenVal.empty() ? 0.0 : std::atof(chosenVal.c_str());
                    else if (key == "current_a") m_partMinCurrentA = chosenVal.empty() ? 0.0 : std::atof(chosenVal.c_str());
                    else if (key == "dcr_mohm") m_partMaxDcrMohm = chosenVal.empty() ? 0.0 : std::atof(chosenVal.c_str());
                    else if (key == "efficiency_pct") m_partMinEffPct = chosenVal.empty() ? 0.0 : std::atof(chosenVal.c_str());
                    else if (key == "tolerance_pct") m_partMaxTolPct = chosenVal.empty() ? 0.0 : std::atof(chosenVal.c_str());
                    else if (key == "temp_max_c") m_partMinTempC = chosenVal.empty() ? 0 : std::atoi(chosenVal.c_str());
                    else if (key == "ripple_mv") m_partMaxRippleMv = chosenVal.empty() ? 0.0 : std::atof(chosenVal.c_str());
                    else if (key == "height_mm") m_partMaxHeightMm = chosenVal.empty() ? 0.0 : std::atof(chosenVal.c_str());
                    else if (key.rfind("extra:", 0) == 0)
                    {
                        const std::string ek = key.substr(6);
                        if (chosenVal.empty()) m_partExtraFacets.erase(ek);
                        else m_partExtraFacets[ek] = chosenVal;
                    }
                    PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                        self->rebuildDynamicCategoryFilters();
                        self->rebuildPartList();
                    });
                };

                {
                    LixteenMenuEntry allE;
                    allE.label     = Wx("全部 (" + fg.label + ")");
                    allE.checkable = true;
                    allE.radio     = true;
                    allE.checked   = !isAct;
                    allE.action    = [applyVal]() { applyVal(""); };
                    items.push_back(std::move(allE));
                }
                for (size_t i = 0; i < fg.options.size() && i < 40; ++i)
                {
                    const auto& opt = fg.options[i];
                    bool isSel = (!curRawVal.empty() && curRawVal == opt.value);
                    if (!isSel && isAct)
                    {
                        const double dv = std::atof(opt.value.c_str());
                        if (fg.key == "voltage_v") isSel = (std::abs(m_partMinVoltageV - dv) < 0.01);
                        else if (fg.key == "current_a") isSel = (std::abs(m_partMinCurrentA - dv) < 0.01);
                        else if (fg.key == "dcr_mohm") isSel = (std::abs(m_partMaxDcrMohm - dv) < 0.01);
                        else if (fg.key == "efficiency_pct") isSel = (std::abs(m_partMinEffPct - dv) < 0.01);
                        else if (fg.key == "tolerance_pct") isSel = (std::abs(m_partMaxTolPct - dv) < 0.01);
                        else if (fg.key == "temp_max_c") isSel = (m_partMinTempC == std::atoi(opt.value.c_str()));
                        else if (fg.key == "ripple_mv") isSel = (std::abs(m_partMaxRippleMv - dv) < 0.01);
                        else if (fg.key == "height_mm") isSel = (std::abs(m_partMaxHeightMm - dv) < 0.01);
                    }
                    LixteenMenuEntry e;
                    e.label        = Wx(opt.label);
                    e.shortcutHint = Wx(std::to_string(opt.count));
                    e.checkable    = true;
                    e.radio        = true;
                    e.checked      = isSel;
                    e.action       = [applyVal, v = opt.value]() { applyVal(v); };
                    items.push_back(std::move(e));
                }
                ShowLixteenPopupMenu(weakBtn.get(), items, wxPoint(0, weakBtn->GetSize().y + 2));
            });
            m_dynFilterSizer->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));
            m_partDynFacetBtns.push_back(btn);
        }

        // Source dropdown
        m_partSourceBtn = new MacToolbarButton(m_dynFilterPanel, wxID_ANY, Wx("来源"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        m_partSourceBtn->SetHasDropdown(true);
        m_partSourceBtn->SetMinHeightDip(22);
        wxWeakRef<MacToolbarButton> weakSrc(m_partSourceBtn);
        m_partSourceBtn->Bind(wxEVT_BUTTON, [this, weakSrc](wxCommandEvent&) {
            if (!weakSrc || IsBeingDeleted()) return;
            static const char* kOpts[] = {"全部来源", "基础库", "扩展库", "自建"};
            std::vector<LixteenMenuEntry> items;
            for (int i = 0; i < 4; ++i)
            {
                LixteenMenuEntry e;
                e.label     = Wx(kOpts[i]);
                e.checkable = true;
                e.radio     = true;
                e.checked   = (m_partSourceMode == i);
                e.action    = [this, i]() {
                    m_partSourceMode = i;
                    m_partBasicOnly  = (i == 1);
                    PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                        self->rebuildDynamicCategoryFilters();
                        self->rebuildPartList();
                    });
                };
                items.push_back(std::move(e));
            }
            ShowLixteenPopupMenu(weakSrc.get(), items, wxPoint(0, weakSrc->GetSize().y + 2));
        });
        m_dynFilterSizer->Add(m_partSourceBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));

        // In-stock toggle
        m_partStockBtn = new MacToolbarButton(m_dynFilterPanel, wxID_ANY, Wx("有库存"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        m_partStockBtn->SetMinHeightDip(22);
        m_partStockBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_partInStockOnly = !m_partInStockOnly;
            PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                self->rebuildDynamicCategoryFilters();
                self->rebuildPartList();
            });
        });
        m_dynFilterSizer->Add(m_partStockBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));

        // Active reuse chip
        m_partReuseChipBtn = new MacToolbarButton(m_dynFilterPanel, wxID_ANY, wxEmptyString,
                                                  MacIconId::None, MacButtonVariant::Capsule);
        m_partReuseChipBtn->SetMinHeightDip(22);
        m_partReuseChipBtn->Hide();
        m_partReuseChipBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                self->m_partSymbolReuseFilter.clear();
                self->m_partFootprintReuseFilter.clear();
                self->rebuildDynamicCategoryFilters();
                self->rebuildPartList();
            });
        });
        m_dynFilterSizer->Add(m_partReuseChipBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));

        // Reset button
        m_partResetBtn = new MacToolbarButton(m_dynFilterPanel, wxID_ANY, Wx("重置"),
                                              MacIconId::None, MacButtonVariant::Ghost);
        m_partResetBtn->SetMinHeightDip(22);
        m_partResetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                self->m_pendingSearchMask &= ~2u;
                if (self->m_pendingSearchMask == 0) self->m_searchDebounceTimer.Stop();
                self->m_partQuery.clear();
                self->m_partCategory.clear();
                self->m_partPackageFilter.clear();
                self->m_partValueFilter.clear();
                self->m_partVinFilter.clear();
                self->m_partVoutFilter.clear();
                self->m_partVerifyFilter.clear();
                self->m_partSymbolReuseFilter.clear();
                self->m_partFootprintReuseFilter.clear();
                self->m_partSourceMode    = 0;
                self->m_partBasicOnly     = false;
                self->m_partFavOnly       = false;
                self->m_partMinVoltageV   = 0.0;
                self->m_partMinCurrentA   = 0.0;
                self->m_partMaxDcrMohm    = 0.0;
                self->m_partMinEffPct     = 0.0;
                self->m_partMaxTolPct     = 0.0;
                self->m_partMaxRippleMv   = 0.0;
                self->m_partMaxHeightMm   = 0.0;
                self->m_partMinTempC      = 0;
                self->m_partSpecTag.clear();
                self->m_partExtraFacets.clear();
                self->m_partInStockOnly   = false;
                if (self->m_partSearchCtrl) self->m_partSearchCtrl->ChangeValue(wxEmptyString);
                self->rebuildCategoryTree();
                self->rebuildDynamicCategoryFilters();
                self->rebuildPartList();
            });
        });
        m_dynFilterSizer->Add(m_partResetBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));

        m_partMatchBadge = new MacStatusBadge(m_dynFilterPanel, Wx("0 项"), MacBadgeTone::Accent, false);
        m_dynFilterSizer->Add(m_partMatchBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));

        auto* snapBadge = new MacStatusBadge(
            m_dynFilterPanel,
            Wx("离线精选快照 · 参考价与库存以立创实时行情为准"),
            MacBadgeTone::Neutral,
            false);
        snapBadge->SetName(wxS("lx_catalog_snapshot_badge"));
        snapBadge->SetToolTip(Wx("内置精选阻容感与常用芯片为离线参考快照；点击右侧「刷新行情」可实时同步立创最新库存与阶梯单价"));
        m_dynFilterSizer->Add(snapBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));

        m_partNativeSymBtn = new MacToolbarButton(m_dynFilterPanel, wxID_ANY, Wx("原生符号库"),
                                                  MacIconId::PlaceComponent, MacButtonVariant::Ghost);
        m_partNativeSymBtn->SetMinHeightDip(22);
        m_partNativeSymBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                auto* host = self->m_host;
                if (!host) return;
                if (self->IsModal())
                {
                    if (self->m_uiAlive) self->m_uiAlive->RequestClose();
                    self->EndModal(wxID_CANCEL);
                }
                else
                {
                    self->Hide();
                }
                host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeNativeSymbol", true);
            });
        });
        m_dynFilterSizer->Add(m_partNativeSymBtn, 0, wxALIGN_CENTER_VERTICAL | wxBOTTOM, FromDIP(4));
    }

    auto syncBtn = [&](MacToolbarButton* btn, bool show, const wxString& wantLbl, bool active) {
        if (!btn) return;
        if (btn->IsShown() != show)
        {
            btn->Show(show);
            layoutDirty = true;
        }
        if (!show) return;
        if (btn->GetLabel() != wantLbl)
        {
            btn->SetLabel(wantLbl);
            layoutDirty = true;
        }
        btn->SetBackgroundColour(pal.surfaceBg);
        btn->SetActive(active);
        btn->ApplyTheme(m_dark);
    };

    library::PartFilterQuery scopeQ;
    scopeQ.category     = m_partCategory;
    scopeQ.search_query = m_partQuery;
    const auto facets   = m_host->GetPartsDatabase().ComputePartFacets(scopeQ);

    m_partActiveFacets.clear();
    for (const auto& fg : facets)
    {
        if (fg.options.empty()) continue;
        if (m_partActiveFacets.size() < m_partDynFacetBtns.size())
        {
            m_partActiveFacets.push_back(fg);
        }
    }

    for (std::size_t i = 0; i < m_partDynFacetBtns.size(); ++i)
    {
        if (i >= m_partActiveFacets.size())
        {
            syncBtn(m_partDynFacetBtns[i], false, wxEmptyString, false);
            continue;
        }
        const auto& fg = m_partActiveFacets[i];
        std::string curDisp;
        std::string curRawVal;
        const bool  isAct = resolvePartFacetState(fg, curDisp, curRawVal);
        syncBtn(m_partDynFacetBtns[i],
                true,
                Wx(isAct ? (fg.label + ": " + curDisp) : fg.label),
                isAct);
    }

    static const char* kSrcShort[] = {"来源", "基础库", "扩展库", "自建"};
    syncBtn(m_partSourceBtn, true, Wx(kSrcShort[std::clamp(m_partSourceMode, 0, 3)]), m_partSourceMode != 0);
    syncBtn(m_partStockBtn, true, Wx("有库存"), m_partInStockOnly);

    const bool hasReuse = !m_partSymbolReuseFilter.empty() || !m_partFootprintReuseFilter.empty();
    wxString   reuseLbl;
    if (hasReuse)
    {
        reuseLbl = Wx(!m_partSymbolReuseFilter.empty()
                          ? ("复用符号: " + m_partSymbolReuseFilter + " ×")
                          : ("复用封装: " + m_partFootprintReuseFilter + " ×"));
    }
    syncBtn(m_partReuseChipBtn, hasReuse, reuseLbl, true);
    syncBtn(m_partResetBtn, true, Wx("重置"), false);

    if (m_partMatchBadge)
    {
        m_partMatchBadge->SetBackgroundColour(pal.surfaceBg);
        m_partMatchBadge->ApplyTheme(m_dark);
    }
    if (auto* snapBadge = dynamic_cast<MacStatusBadge*>(m_dynFilterPanel->FindWindow(wxS("lx_catalog_snapshot_badge"))))
    {
        snapBadge->SetBackgroundColour(pal.surfaceBg);
        snapBadge->ApplyTheme(m_dark);
    }
    syncBtn(m_partNativeSymBtn, true, Wx("原生符号库"), false);

    if (layoutDirty)
    {
        m_dynFilterPanel->Layout();
        if (m_paramFilterCard) m_paramFilterCard->Layout();
        if (m_partsPage) m_partsPage->Layout();
    }
}

void LIXTEEN_PARTS_DB_DIALOG::rebuildPartList()
{
    if (!m_host) return;
    library::PartFilterQuery q;
    q.search_query             = m_partQuery;
    q.category                 = m_partCategory;
    q.symbol_lib_id            = m_partSymbolReuseFilter;
    q.footprint_id             = m_partFootprintReuseFilter;
    q.package_code             = m_partPackageFilter;
    q.jlcpcb_basic_only        = m_partBasicOnly || (m_partSourceMode == 1);
    q.favorites_only           = m_partFavOnly;
    q.min_voltage_v            = m_partMinVoltageV;
    q.min_current_a            = m_partMinCurrentA;
    q.max_dcr_or_rds_mohm      = m_partMaxDcrMohm;
    q.min_efficiency_pct       = m_partMinEffPct;
    q.max_tolerance_pct        = m_partMaxTolPct;
    q.min_temp_max_c           = m_partMinTempC;
    q.spec_tag                 = m_partSpecTag;
    q.in_stock_only            = m_partInStockOnly;
    q.max_height_mm            = m_partMaxHeightMm;
    q.vin_filter               = m_partVinFilter;
    q.vout_filter              = m_partVoutFilter;
    q.max_ripple_mv            = m_partMaxRippleMv;
    q.verify_status            = m_partVerifyFilter;
    q.sort_mode                = m_partSortMode;
    for (const auto& [ek, ev] : m_partExtraFacets)
        q.extra_facet_filters.emplace_back(ek, ev);

    auto isForeignProjectLocalLibId = [](std::string_view libId) -> bool
    {
        const std::string nick = LowerAscii(ExtractLibNick(libId));
        return nick.size() > 6 && nick.compare(nick.size() - 6, 6, "_agent") == 0;
    };

    auto raw = m_host->GetPartsDatabase().QueryParts(q);
    m_filteredParts.clear();
    m_filteredParts.reserve(raw.size());
    for (auto& rec : raw)
    {
        if (rec.is_user_custom &&
            (isForeignProjectLocalLibId(rec.symbol_lib_id) || isForeignProjectLocalLibId(rec.footprint_id)))
        {
            continue;
        }
        if (m_partSourceMode == 2 && LowerAscii(rec.jlcpcb_class) == "basic") continue;
        if (m_partSourceMode == 3 && !rec.is_user_custom) continue;
        m_filteredParts.push_back(std::move(rec));
    }

    if (m_partMatchBadge)
    {
        m_partMatchBadge->SetBadge(
            Wx(std::to_string(m_filteredParts.size()) + " 项"),
            m_filteredParts.empty() ? MacBadgeTone::Warning : MacBadgeTone::Accent, false);
    }
    if (m_partListBox)
    {
        m_partListBox->RefreshCount();
        int keepSel = m_filteredParts.empty() ? wxNOT_FOUND : 0;
        if (!m_selectedPartId.empty())
        {
            for (size_t i = 0; i < m_filteredParts.size(); ++i)
                if (m_filteredParts[i].part_id == m_selectedPartId) { keepSel = static_cast<int>(i); break; }
        }
        m_partListBox->SetSelection(keepSel);
    }
    updatePartInspector(true);
}

void LIXTEEN_PARTS_DB_DIALOG::rebuildPartAvlCard(const library::PartRecord& aPart)
{
    if (!m_host || !m_partAvlCard || !m_partAvlListPanel || !m_partAvlListSizer) return;
    SafeClearSizer(m_partAvlListSizer);

    const auto pal  = GetMacPalette(m_dark);
    const auto alts = m_host->GetPartsDatabase().GetPartAlternates(aPart.part_id);
    if (m_partAvlTitle)
        m_partAvlTitle->SetLabel(Wx("替代厂商 (" + std::to_string(alts.size()) + ")"));

    const size_t showLimit = (std::min<size_t>)(alts.size(), 4);
    for (size_t i = 0; i < showLimit; ++i)
    {
        const auto& a = alts[i];
        auto* rowSz = new wxBoxSizer(wxHORIZONTAL);
        std::string txt = (a.is_primary ? "★ " : "") +
                          (a.manufacturer.empty() ? "厂商" : a.manufacturer) +
                          (a.mpn.empty() ? "" : (" · " + a.mpn)) +
                          (a.lcsc_part.empty() ? "" : (" · " + a.lcsc_part));
        if (a.unit_price_cny > 0.0)
        {
            char pbuf[32]{};
            std::snprintf(pbuf, sizeof(pbuf), " · ¥%.3f", a.unit_price_cny);
            txt += pbuf;
        }
        auto* lbl = new wxStaticText(m_partAvlListPanel, wxID_ANY, Wx(txt),
                                     wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(lbl, LIXTEEN_FONT_ROLE::CAPTION,
                                 a.is_primary ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
        lbl->SetBackgroundColour(pal.surfaceBg);
        lbl->SetForegroundColour(a.is_primary ? pal.textPrimary : pal.textSecondary);
        rowSz->Add(lbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        if (a.is_primary)
        {
            auto* pri = new MacStatusBadge(m_partAvlListPanel, Wx("主选"), MacBadgeTone::Accent, false);
            pri->SetBackgroundColour(pal.surfaceBg);
            pri->ApplyTheme(m_dark);
            rowSz->Add(pri, 0, wxALIGN_CENTER_VERTICAL);
        }
        else
        {
            auto* setBtn = new MacToolbarButton(m_partAvlListPanel, wxID_ANY, Wx("设为主选"),
                                                MacIconId::None, MacButtonVariant::Ghost);
            setBtn->SetMinHeightDip(20);
            setBtn->SetBackgroundColour(pal.surfaceBg);
            setBtn->ApplyTheme(m_dark);
            const std::string partId = aPart.part_id;
            const std::int64_t altId = a.alt_id;
            setBtn->Bind(wxEVT_BUTTON, [this, partId, altId](wxCommandEvent&) {
                if (m_host && m_host->GetPartsDatabase().SetPrimaryPartAlternate(partId, altId))
                {
                    PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                        self->rebuildPartList();
                    });
                }
            });
            rowSz->Add(setBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

            auto* delBtn = new MacToolbarButton(m_partAvlListPanel, wxID_ANY, Wx("×"),
                                                MacIconId::None, MacButtonVariant::Ghost);
            delBtn->SetMinHeightDip(20);
            delBtn->SetBackgroundColour(pal.surfaceBg);
            delBtn->ApplyTheme(m_dark);
            delBtn->Bind(wxEVT_BUTTON, [this, altId](wxCommandEvent&) {
                if (m_host && m_host->GetPartsDatabase().DeletePartAlternate(altId))
                {
                    PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                        self->rebuildPartList();
                    });
                }
            });
            rowSz->Add(delBtn, 0, wxALIGN_CENTER_VERTICAL);
        }
        m_partAvlListSizer->Add(rowSz, 0, wxEXPAND | wxTOP, FromDIP(3));
    }
    m_partAvlListPanel->Layout();
    m_partAvlCard->Layout();
}

void LIXTEEN_PARTS_DB_DIALOG::openAddManualAlternateDialog(const std::string& aPartId)
{
    if (!m_host || aPartId.empty()) return;
    if (ShowAddAlternateVendorModal(this, m_host, aPartId))
    {
        rebuildPartList();
        setStatusMessage(Wx("已添加替代厂商"));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::updatePartInspector(bool aFillEditor)
{
    if (!m_host || !m_partListBox) return;
    const int sel = m_partListBox->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredParts.size())
    {
        m_selectedPartId.clear();
        if (m_partInspTitle) m_partInspTitle->SetLabel(Wx("未命中器件"));
        if (m_partVerifyBadge) m_partVerifyBadge->SetBadge(Wx("未选择"), MacBadgeTone::Neutral, false);
        if (m_partMarketLbl) m_partMarketLbl->SetLabel(wxEmptyString);
        if (m_partAvlListSizer) SafeClearSizer(m_partAvlListSizer);
        if (m_partAvlTitle) m_partAvlTitle->SetLabel(wxEmptyString);
        if (m_partSymUnitBar) m_partSymUnitBar->Hide();
        if (m_partPlaceAllBtn) m_partPlaceAllBtn->Hide();
        if (m_partFavBtn)
        {
            m_partFavBtn->SetActive(false);
            m_partFavBtn->SetLabel(Wx("☆ 收藏"));
        }
        if (m_partPreview) { m_partPreview->SetData(nullptr, library::FootprintPreviewGeometry{}); m_partPreview->SetPartContext(nullptr); }
        if (m_partSymPreview) m_partSymPreview->SetPartSymbol(nullptr, 1);
        if (m_partSpecPanel) m_partSpecPanel->SetPart(nullptr, nullptr);
        return;
    }

    const auto& p    = m_filteredParts[static_cast<std::size_t>(sel)];
    m_selectedPartId = p.part_id;
    auto&       db   = m_host->GetPartsDatabase();
    const auto* fp   = db.FindFootprint(p.footprint_id);
    const auto  geom = db.GetFootprintPreview(p.footprint_id);
    if (m_partPreview)
    {
        m_partPreview->SetPartContext(&p);
        m_partPreview->SetData(fp, geom);
    }

    m_partSymbolUnit     = 1;
    m_partSymbolMaxUnits = 1;
    if (m_partSymPreview)
    {
        const std::string symLibPath = m_host->ResolveGlobalSymbolLibPath(p.symbol_lib_id);
        const int maxUnits           = m_partSymPreview->SetPartSymbol(&p, m_partSymbolUnit, symLibPath);
        m_partSymbolMaxUnits         = (std::max)(1, maxUnits);
        if (m_partSymUnitBar && m_partSymUnitSizer)
        {
            SafeClearSizer(m_partSymUnitSizer);
            m_partSymUnitBtns.clear();
            if (maxUnits > 1)
            {
                const auto& uNames = m_partSymPreview->UnitNames();
                for (int u = 1; u <= maxUnits; ++u)
                {
                    std::string lbl = "Unit " + std::string(1, static_cast<char>('A' + u - 1));
                    if (static_cast<size_t>(u - 1) < uNames.size() && uNames[static_cast<size_t>(u - 1)].size() <= 14)
                        lbl = uNames[static_cast<size_t>(u - 1)];
                    auto* ub = new MacToolbarButton(m_partSymUnitBar, wxID_ANY, Wx(lbl),
                                                    MacIconId::None, MacButtonVariant::Capsule);
                    ub->SetMinHeightDip(20);
                    ub->SetActive(u == m_partSymbolUnit);
                    ub->ApplyTheme(m_dark);
                    ub->Bind(wxEVT_BUTTON, [this, u, pCopy = p, symLibPath](wxCommandEvent&) {
                        m_partSymbolUnit = u;
                        for (size_t i = 0; i < m_partSymUnitBtns.size(); ++i)
                            m_partSymUnitBtns[i]->SetActive(static_cast<int>(i + 1) == m_partSymbolUnit);
                        if (m_partSymPreview) m_partSymPreview->SetPartSymbol(&pCopy, m_partSymbolUnit, symLibPath);
                        if (m_partPlaceBtn && m_partSymbolMaxUnits > 1)
                        {
                            const std::string uCh(1, static_cast<char>('A' + m_partSymbolUnit - 1));
                            m_partPlaceBtn->SetLabel(Wx(
                                m_partSymbolUnit == 1
                                    ? ("逐区放置 (A~" + std::string(1, static_cast<char>('A' + m_partSymbolMaxUnits - 1)) + ")")
                                    : ("放 Unit " + uCh)));
                        }
                    });
                    m_partSymUnitSizer->Add(ub, 0, wxRIGHT, FromDIP(4));
                    m_partSymUnitBtns.push_back(ub);
                }
            }
            m_partSymUnitBar->Show(maxUnits > 1);
        }
    }
    if (m_partPlaceBtn)
    {
        m_partPlaceBtn->SetLabel(Wx(
            m_partSymbolMaxUnits > 1
                ? ("逐区放置 (A~" + std::string(1, static_cast<char>('A' + m_partSymbolMaxUnits - 1)) + ")")
                : "放置到原理图"));
    }
    if (m_partPlaceAllBtn) m_partPlaceAllBtn->Show(m_partSymbolMaxUnits > 1);
    if (m_partRepartBtn) m_partRepartBtn->Show((fp && fp->pin_count >= 8) || m_partSymbolMaxUnits > 1);

    if (m_partSpecPanel) m_partSpecPanel->SetPart(&p, fp);
    if (m_partInspTitle) m_partInspTitle->SetLabel(Wx(FormatCleanPartDisplayName(p)));
    const std::string effVerify = p.footprint_id.empty() ? "error" : p.verify_status;
    if (m_partVerifyBadge)
        m_partVerifyBadge->SetBadge(Wx(VerifyStatusLabel(effVerify)), VerifyBadgeTone(effVerify), true);
    if (m_partFavBtn)
    {
        m_partFavBtn->SetLabel(Wx(p.is_favorite ? "★ 已收藏" : "☆ 收藏"));
        m_partFavBtn->SetActive(p.is_favorite);
    }

    if (m_partMarketLbl)
    {
        char mbuf[192]{};
        const char* srcTag = (p.market_updated_at > 0) ? "  ·  已联网刷新" : "  ·  离线快照参考";
        if (p.lcsc_price_cny > 0.0 && p.lcsc_stock >= 0)
            std::snprintf(mbuf, sizeof(mbuf), "库存: %d  |  单价: ¥%.4f%s", p.lcsc_stock, p.lcsc_price_cny, srcTag);
        else if (p.lcsc_stock >= 0)
            std::snprintf(mbuf, sizeof(mbuf), "库存: %d  |  单价: -%s", p.lcsc_stock, srcTag);
        else if (p.lcsc_price_cny > 0.0)
            std::snprintf(mbuf, sizeof(mbuf), "单价: ¥%.4f  |  库存: -%s", p.lcsc_price_cny, srcTag);
        else
            std::snprintf(mbuf, sizeof(mbuf), "库存: -  |  单价: -%s", srcTag);
        m_partMarketLbl->SetLabel(Wx(mbuf));
    }

    rebuildPartAvlCard(p);

    if (aFillEditor)
    {
        if (m_edPartIdCtrl) m_edPartIdCtrl->SetValue(Wx(p.part_id));
        if (m_edPartCatCtrl) m_edPartCatCtrl->SetValue(Wx(p.category + "|" + p.symbol_lib_id));
        if (m_edPartValCtrl) m_edPartValCtrl->SetValue(Wx(p.value));
        if (m_edPartHeightCtrl)
            m_edPartHeightCtrl->SetValue(p.height_mm > 0.01 ? Wx(FormatMm(p.height_mm)) : wxString());
        if (m_edPartFpCtrl) m_edPartFpCtrl->SetValue(Wx(p.footprint_id));
        if (m_edPartLcscCtrl) m_edPartLcscCtrl->SetValue(Wx(p.lcsc_part));
        if (m_edPartMpnCtrl) m_edPartMpnCtrl->SetValue(Wx(p.mpn));
        if (m_edPartMfrCtrl) m_edPartMfrCtrl->SetValue(Wx(p.manufacturer));
        if (m_edPartSpecsCtrl) m_edPartSpecsCtrl->SetValue(Wx(p.specs));
        if (m_edPartDsCtrl) m_edPartDsCtrl->SetValue(Wx(p.datasheet_url));
        if (m_edPartBuyCtrl) m_edPartBuyCtrl->SetValue(Wx(p.purchase_url));
    }
    if (m_partInspCard) m_partInspCard->Layout();
}

void LIXTEEN_PARTS_DB_DIALOG::updatePartInspectorEditMode()
{
    if (m_partSpecPanel) m_partSpecPanel->Show(!m_partEditMode);
    if (m_partAvlCard) m_partAvlCard->Show(!m_partEditMode);
    if (m_partEditPanel) m_partEditPanel->Show(m_partEditMode);
    if (m_partEditToggleBtn)
    {
        m_partEditToggleBtn->SetLabel(Wx(m_partEditMode ? "返回" : "编辑"));
        m_partEditToggleBtn->SetActive(m_partEditMode);
    }
    if (m_partInspCard) m_partInspCard->Layout();
}

void LIXTEEN_PARTS_DB_DIALOG::refreshMarketQuoteForSelectedPart()
{
    if (!m_host || m_selectedPartId.empty() || m_quoteBusy.load() || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    const auto* cur = m_host->GetPartsDatabase().FindPart(m_selectedPartId);
    if (!cur || cur->lcsc_part.empty())
    {
        setStatusMessage(Wx("当前器件未填写立创编号 (Cxxxxx)"), true);
        return;
    }
    const std::string           partId       = cur->part_id;
    const std::string           lcscCode     = cur->lcsc_part;
    const std::filesystem::path expectedRoot = m_host->GetUserLibraryRoot();

    joinWorker();
    m_uiAlive->cancel.store(false, std::memory_order_release);
    m_quoteBusy.store(true);
    if (m_partRefreshQuoteBtn) m_partRefreshQuoteBtn->Enable(false);
    setStatusMessage(Wx("正在刷新 " + lcscCode + " 行情..."));

    const auto alive = m_uiAlive;
    m_worker = std::thread([this, alive, partId, lcscCode, expectedRoot]() {
        int         stock = -1;
        double      price = 0.0;
        std::string tiers, dsUrl, imgUrl, err;
        bool        ok = false;
        try
        {
            ok = library::FetchLcscMarketQuote(lcscCode, stock, price, tiers, dsUrl, imgUrl, &err);
        }
        catch (const std::exception& ex)
        {
            ok  = false;
            err = ex.what();
        }
        catch (...)
        {
            ok  = false;
            err = "查询立创行情时发生内部异常";
        }
        if (alive->IsCancelled()) return;

        PostToUiIfAlive(
            alive, this,
            [partId, lcscCode, expectedRoot, ok, stock, price, tiers, dsUrl, imgUrl, err](
                LIXTEEN_PARTS_DB_DIALOG* self) {
                self->m_quoteBusy.store(false);
                if (self->m_partRefreshQuoteBtn) self->m_partRefreshQuoteBtn->Enable(true);
                if (!self->m_host || self->m_host->GetUserLibraryRoot() != expectedRoot) return;
                if (!ok)
                {
                    self->setStatusMessage(Wx("刷新失败: " + err), true);
                    return;
                }
                self->m_host->GetPartsDatabase().UpdatePartMarketInfo(
                    partId, stock, price, tiers, dsUrl, imgUrl);
                self->rebuildPartList();
                self->setStatusMessage(Wx("已更新 " + lcscCode + " 库存与单价"));
            });
    });
}

void LIXTEEN_PARTS_DB_DIALOG::saveCustomPartFromEditor()
{
    if (!m_host || !m_edPartIdCtrl || !m_edPartValCtrl) return;
    library::PartRecord rec;
    rec.part_id = TrimAscii(SafeUtf8(m_edPartIdCtrl->GetValue()));
    const std::string catSym = TrimAscii(SafeUtf8(m_edPartCatCtrl ? m_edPartCatCtrl->GetValue() : wxString()));
    const auto bar           = catSym.find('|');
    rec.category             = (bar == std::string::npos) ? "custom" : TrimAscii(catSym.substr(0, bar));
    rec.symbol_lib_id        = (bar == std::string::npos) ? "LX_SYM_Passive:R" : TrimAscii(catSym.substr(bar + 1));
    if (rec.category.empty()) rec.category = "custom";
    if (rec.symbol_lib_id.empty()) rec.symbol_lib_id = "LX_SYM_Passive:R";
    rec.value        = TrimAscii(SafeUtf8(m_edPartValCtrl->GetValue()));
    rec.footprint_id = TrimAscii(SafeUtf8(m_edPartFpCtrl ? m_edPartFpCtrl->GetValue() : wxString()));
    rec.package_code = library::NormalizePackageToken(rec.footprint_id);
    if (rec.package_code.empty()) rec.package_code = StripLibPrefix(rec.footprint_id);
    if (m_edPartHeightCtrl)
    {
        double hv = 0.0;
        if (m_edPartHeightCtrl->GetValue().ToDouble(&hv) && hv > 0.0) rec.height_mm = hv;
    }
    rec.lcsc_part     = TrimAscii(SafeUtf8(m_edPartLcscCtrl ? m_edPartLcscCtrl->GetValue() : wxString()));
    rec.mpn           = TrimAscii(SafeUtf8(m_edPartMpnCtrl ? m_edPartMpnCtrl->GetValue() : wxString()));
    rec.manufacturer  = TrimAscii(SafeUtf8(m_edPartMfrCtrl ? m_edPartMfrCtrl->GetValue() : wxString()));
    rec.specs         = TrimAscii(SafeUtf8(m_edPartSpecsCtrl ? m_edPartSpecsCtrl->GetValue() : wxString()));
    rec.datasheet_url = TrimAscii(SafeUtf8(m_edPartDsCtrl ? m_edPartDsCtrl->GetValue() : wxString()));
    rec.purchase_url  = TrimAscii(SafeUtf8(m_edPartBuyCtrl ? m_edPartBuyCtrl->GetValue() : wxString()));
    std::string preservedTitle;
    if (const auto* existing = m_host->GetPartsDatabase().FindPart(rec.part_id))
    {
        rec.image_local_path     = existing->image_local_path;
        rec.image_url            = existing->image_url;
        rec.datasheet_local_path = existing->datasheet_local_path;
        rec.lcsc_stock           = existing->lcsc_stock;
        rec.lcsc_price_cny       = existing->lcsc_price_cny;
        rec.price_tiers_json     = existing->price_tiers_json;
        rec.params_json          = existing->params_json;
        rec.extra_specs_json     = existing->extra_specs_json;
        rec.is_favorite          = existing->is_favorite;
        rec.jlcpcb_class         = existing->jlcpcb_class;
        if (LowerAscii(rec.category) == LowerAscii(existing->category))
        {
            rec.subcategory = existing->subcategory;
        }
        if (rec.value == existing->value && rec.package_code == existing->package_code && !existing->title.empty())
        {
            preservedTitle = existing->title;
        }
        // Never blindly carry over "verified" if footprint was changed or cleared!
        if (rec.footprint_id.empty())
        {
            rec.verify_status = "error";
            rec.verified_note = "器件未绑定 PCB 封装";
        }
        else if (rec.footprint_id != existing->footprint_id || rec.symbol_lib_id != existing->symbol_lib_id)
        {
            rec.verify_status = "unverified";
            rec.verified_note = "符号或封装已变更，请重新 LRC 核查";
        }
        else
        {
            rec.verify_status = existing->verify_status;
            rec.verified_note = existing->verified_note;
        }
    }
    else
    {
        rec.verify_status = rec.footprint_id.empty() ? "error" : "unverified";
        rec.verified_note = rec.footprint_id.empty() ? "器件未绑定 PCB 封装" : "新录入器件，请点击核查验证";
    }
    if (rec.purchase_url.find("item.szlcsc.com") != std::string::npos)
    {
        rec.purchase_url = rec.lcsc_part.empty() ? std::string() : ("https://so.szlcsc.com/global.html?k=" + rec.lcsc_part);
    }
    if (rec.datasheet_url.find("item.szlcsc.com") != std::string::npos)
    {
        rec.datasheet_url.clear();
    }
    rec.category = library::NormalizePartCategory(rec.category, rec.symbol_lib_id, rec.value + " " + rec.specs);
    rec.title    = !preservedTitle.empty()
                       ? preservedTitle
                       : (rec.value + (rec.package_code.empty() ? "" : (" (" + rec.package_code + ")")));
    rec.keywords = LowerAscii(rec.value + " " + rec.lcsc_part + " " + rec.mpn + " " + rec.manufacturer + " " + rec.package_code);
    library::PopulatePartIndexedParameters(rec);

    std::string err;
    if (m_host->GetPartsDatabase().UpsertCustomPart(rec, &err))
    {
        m_selectedPartId = rec.part_id;
        m_partEditMode   = false;
        updatePartInspectorEditMode();
        rebuildCategoryTree();
        rebuildDynamicCategoryFilters();
        rebuildPartList();
        updateActiveTabLayout();
        setStatusMessage(Wx("已保存器件: " + rec.part_id));
    }
    else
    {
        setStatusMessage(Wx("保存失败: " + err), true);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::deleteSelectedPart()
{
    if (!m_host || m_selectedPartId.empty()) return;
    auto& db = m_host->GetPartsDatabase();
    const auto* p = db.FindPart(m_selectedPartId);
    const std::string delId = m_selectedPartId;
    const std::string disp  = p ? FormatCleanPartDisplayName(*p) : delId;
    const bool isBuiltin    = p && !p->is_user_custom;

    std::string msg = "确认删除器件「" + disp + "」 (" + delId + ") 吗？";
    if (isBuiltin)
        msg += "\n（这是内置标准器件，删除后重启不会复活，可随时在右上角「库路径→恢复默认内置库」中还原。）";
    if (!ShowLixteenConfirmDialog(this, m_host, "删除器件", msg, "确认删除", true))
        return;

    std::string err;
    if (db.DeleteCustomPart(delId, &err))
    {
        m_selectedPartId.clear();
        rebuildCategoryTree();
        rebuildDynamicCategoryFilters();
        rebuildPartList();
        updateActiveTabLayout();
        setStatusMessage(Wx("已删除器件: " + disp));
    }
    else
    {
        setStatusMessage(Wx("删除失败: " + err), true);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::toggleFavoritePartById(const std::string& aPartId)
{
    if (!m_host || aPartId.empty()) return;
    const auto* cur = m_host->GetPartsDatabase().FindPart(aPartId);
    if (!cur) return;
    const bool nextFav = !cur->is_favorite;
    m_host->GetPartsDatabase().SetPartFavorite(aPartId, nextFav);
    rebuildCategoryTree();
    rebuildPartList();
    setStatusMessage(Wx(nextFav ? "已加入「我的收藏」" : "已移出「我的收藏」"));
}

void LIXTEEN_PARTS_DB_DIALOG::toggleFavoriteSelectedPart()
{
    toggleFavoritePartById(m_selectedPartId);
}

void LIXTEEN_PARTS_DB_DIALOG::openReclassifyMenuForPart(const std::string& aPartId,
                                                        wxWindow*          aAnchor,
                                                        const wxPoint&     aLocalPos)
{
    if (!m_host || aPartId.empty() || !aAnchor) return;
    const auto& db = m_host->GetPartsDatabase();
    const auto* p  = db.FindPart(aPartId);
    if (!p) return;
    const std::string curCat = p->subcategory.empty() ? p->category : p->subcategory;

    const auto allCats = db.ListCategories();
    std::vector<library::PartCategoryRecord> roots;
    std::map<std::string, std::vector<library::PartCategoryRecord>> kids;
    for (const auto& c : allCats)
    {
        if (c.parent_code.empty()) roots.push_back(c);
        else kids[c.parent_code].push_back(c);
    }

    auto applyCat = [this, aPartId](const std::string& targetCode, const std::string& dispName) {
        if (!m_host) return;
        std::string err;
        if (m_host->GetPartsDatabase().SetPartCategory(aPartId, targetCode, &err))
        {
            PostToUiIfAlive(m_uiAlive, this, [dispName](LIXTEEN_PARTS_DB_DIALOG* self) {
                self->rebuildCategoryTree();
                self->rebuildDynamicCategoryFilters();
                self->rebuildPartList();
                self->setStatusMessage(Wx("已归类至「" + dispName + "」"));
            });
        }
        else
        {
            setStatusMessage(Wx("归类失败: " + err), true);
        }
    };

    std::vector<LixteenMenuEntry> items;
    for (const auto& r : roots)
    {
        const auto it = kids.find(r.code);
        if (it != kids.end() && !it->second.empty())
        {
            LixteenMenuEntry sub;
            sub.kind  = LixteenMenuEntry::Kind::Submenu;
            sub.label = Wx(r.display_name);

            LixteenMenuEntry rootItem;
            rootItem.label     = Wx(r.display_name + " (默认大类)");
            rootItem.checkable = true;
            rootItem.radio     = true;
            rootItem.checked   = (curCat == r.code);
            rootItem.action    = [applyCat, code = r.code, name = r.display_name]() { applyCat(code, name); };
            sub.children.push_back(std::move(rootItem));

            LixteenMenuEntry sep;
            sep.kind = LixteenMenuEntry::Kind::Separator;
            sub.children.push_back(std::move(sep));

            for (const auto& ch : it->second)
            {
                LixteenMenuEntry ce;
                ce.label     = Wx(ch.display_name);
                ce.checkable = true;
                ce.radio     = true;
                ce.checked   = (curCat == ch.code);
                ce.action    = [applyCat, code = ch.code, name = r.display_name + " / " + ch.display_name]() {
                    applyCat(code, name);
                };
                sub.children.push_back(std::move(ce));
            }
            items.push_back(std::move(sub));
        }
        else
        {
            LixteenMenuEntry e;
            e.label     = Wx(r.display_name);
            e.checkable = true;
            e.radio     = true;
            e.checked   = (curCat == r.code);
            e.action    = [applyCat, code = r.code, name = r.display_name]() { applyCat(code, name); };
            items.push_back(std::move(e));
        }
    }
    ShowLixteenPopupMenu(aAnchor, items, aLocalPos);
}

void LIXTEEN_PARTS_DB_DIALOG::openPartRowContextMenu(const std::string& aPartId,
                                                     wxWindow*          aAnchor,
                                                     const wxPoint&     aLocalPos)
{
    if (!m_host || aPartId.empty() || !aAnchor) return;
    const auto* p = m_host->GetPartsDatabase().FindPart(aPartId);
    if (!p) return;
    const bool isFav = p->is_favorite;

    std::vector<LixteenMenuEntry> items;
    {
        LixteenMenuEntry e;
        e.label  = Wx(isFav ? "☆ 移出我的收藏" : "★ 加入我的收藏");
        e.action = [this, aPartId]() { toggleFavoritePartById(aPartId); };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("归类到分类...");
        e.action = [this, aPartId, aAnchor, aLocalPos]() {
            PostToUiIfAlive(m_uiAlive, this, [aPartId, aAnchor, aLocalPos](LIXTEEN_PARTS_DB_DIALOG* self) {
                self->openReclassifyMenuForPart(aPartId, aAnchor, aLocalPos);
            });
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("LRC 核查与联网核验...");
        e.action = [this, aPartId]() {
            if (!m_host) return;
            if (const auto* pr = m_host->GetPartsDatabase().FindPart(aPartId))
                openLrcVerifyDialog(pr->part_id, pr->symbol_lib_id, pr->footprint_id, pr->category, pr->sync_source);
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("编辑器件参数");
        e.action = [this]() {
            m_partEditMode = true;
            updatePartInspectorEditMode();
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(sep));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("删除器件");
        e.tint   = MacSemanticTint::Red;
        e.action = [this]() { deleteSelectedPart(); };
        items.push_back(std::move(e));
    }
    ShowLixteenPopupMenu(aAnchor, items, aLocalPos);
}

void LIXTEEN_PARTS_DB_DIALOG::openSymbolRowContextMenu(const std::string& aSymId,
                                                       wxWindow*          aAnchor,
                                                       const wxPoint&     aLocalPos)
{
    if (!m_host || aSymId.empty() || !aAnchor) return;
    std::vector<LixteenMenuEntry> items;
    wxWeakRef<LIXTEEN_PARTS_DB_DIALOG> selfWeak(this);
    {
        LixteenMenuEntry e;
        e.label  = Wx("编辑符号属性");
        e.action = [selfWeak, aSymId]() {
            if (auto* self = selfWeak.get())
            {
                self->m_selectedSymId = aSymId;
                if (self->m_symEditCard && !self->m_symEditCard->IsShown())
                {
                    self->toggleCustomSymbolCard(false);
                }
                else
                {
                    self->m_editingExistingSymId = aSymId;
                    self->updateGlobalSymbolInspector();
                }
            }
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("在原生符号编辑器中打开");
        e.action = [this, aSymId]() { if (m_host) m_host->OpenSymbolInNativeEditor(aSymId); };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("LRC 核查...");
        e.action = [this, aSymId]() {
            if (!m_host) return;
            if (const auto* s = m_host->GetPartsDatabase().FindSymbol(aSymId))
                openLrcVerifyDialog({}, s->symbol_id, s->default_footprint_id, s->category, s->source_kind);
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(sep));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("删除符号");
        e.tint   = MacSemanticTint::Red;
        e.action = [this]() { deleteSelectedGlobalSymbol(); };
        items.push_back(std::move(e));
    }
    ShowLixteenPopupMenu(aAnchor, items, aLocalPos);
}

void LIXTEEN_PARTS_DB_DIALOG::openFootprintRowContextMenu(const std::string& aFpId,
                                                          wxWindow*          aAnchor,
                                                          const wxPoint&     aLocalPos)
{
    if (!m_host || aFpId.empty() || !aAnchor) return;
    std::vector<LixteenMenuEntry> items;
    wxWeakRef<LIXTEEN_PARTS_DB_DIALOG> selfWeak(this);
    {
        LixteenMenuEntry e;
        e.label  = Wx("编辑封装属性");
        e.action = [selfWeak, aFpId]() {
            if (auto* self = selfWeak.get())
            {
                self->m_selectedFpId = aFpId;
                if (self->m_fpNewCard && !self->m_fpNewCard->IsShown())
                {
                    self->toggleCustomFootprintCard(false);
                }
                else
                {
                    self->m_editingExistingFpId = aFpId;
                    self->updateFootprintInspector();
                }
            }
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("在原生封装编辑器中打开");
        e.action = [this, aFpId]() { if (m_host) m_host->OpenFootprintInNativeEditor(aFpId); };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("放到 PCB");
        e.action = [this]() { placeSelectedFootprintInPcb(); };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("LRC 核查...");
        e.action = [this, aFpId]() {
            if (!m_host) return;
            if (const auto* f = m_host->GetPartsDatabase().FindFootprint(aFpId))
                openLrcVerifyDialog({}, {}, f->footprint_id, f->package_family, f->source_kind);
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(sep));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("删除封装");
        e.tint   = MacSemanticTint::Red;
        e.action = [this]() { deleteSelectedGlobalFootprint(); };
        items.push_back(std::move(e));
    }
    ShowLixteenPopupMenu(aAnchor, items, aLocalPos);
}

void LIXTEEN_PARTS_DB_DIALOG::applySelectedPartToSchematicSelection()
{
    if (!m_host || m_selectedPartId.empty()) return;
    auto&       db = m_host->GetPartsDatabase();
    library::PartsDatabase::SetGlobalActiveInstance(&db);
    const auto* p  = db.FindPart(m_selectedPartId);
    if (!p) return;

    nlohmann::json listArr;
    if (!m_host->ListActiveSchematicComponentsJson(listArr) || !listArr.is_array()) return;

    auto extractCanonicalRefFamily = [](std::string_view aRawRef,
                                        std::string_view aLibId,
                                        std::string_view aCategory) -> std::string
    {
        std::string lead;
        for (char ch : TrimAscii(aRawRef))
        {
            if (std::isalpha(static_cast<unsigned char>(ch)) != 0)
                lead.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
            else
                break;
        }
        if (lead == "FB") lead = "L";
        if (lead == "CN" || lead == "P" || lead == "CON") lead = "J";
        if (lead == "VT" || lead == "TR") lead = "Q";
        if (lead == "X" || lead == "XTAL") lead = "Y";
        if (lead == "IC") lead = "U";
        if (lead == "LED") lead = "D";
        if (lead == "KEY" || lead == "BTN" || lead == "S") lead = "SW";
        if (!lead.empty()) return lead;

        const std::string catLow = LowerAscii(TrimAscii(aCategory));
        if (catLow.rfind("resistor", 0) == 0) return "R";
        if (catLow.rfind("capacitor", 0) == 0) return "C";
        if (catLow.rfind("inductor", 0) == 0) return "L";
        if (catLow.rfind("crystal", 0) == 0) return "Y";
        if (catLow.rfind("switch", 0) == 0) return "SW";
        if (catLow.rfind("connector", 0) == 0) return "J";

        const std::string itemLow = LowerAscii(StripLibPrefix(aLibId));
        if (itemLow == "r" || itemLow.rfind("res", 0) == 0) return "R";
        if (itemLow == "c" || itemLow.rfind("cap", 0) == 0 || itemLow.rfind("cp", 0) == 0) return "C";
        if (itemLow == "l" || itemLow == "fb" || itemLow.rfind("ind", 0) == 0) return "L";
        if (itemLow == "d" || itemLow.rfind("led", 0) == 0 || itemLow.rfind("diode", 0) == 0) return "D";
        if (itemLow.rfind("nmos", 0) == 0 || itemLow.rfind("pmos", 0) == 0 ||
            itemLow.rfind("npn", 0) == 0 || itemLow.rfind("pnp", 0) == 0 || itemLow.rfind("q_", 0) == 0)
            return "Q";
        if (itemLow.rfind("conn", 0) == 0 || itemLow.rfind("usb", 0) == 0 || itemLow.rfind("hdr", 0) == 0)
            return "J";
        if (!catLow.empty() && (catLow.rfind("mcu", 0) == 0 || catLow.rfind("power_ic", 0) == 0 ||
                                catLow.rfind("analog", 0) == 0 || catLow.rfind("memory", 0) == 0 ||
                                catLow.rfind("interface", 0) == 0 || catLow.rfind("sensor", 0) == 0))
            return "U";
        return {};
    };

    auto inferPinCountFromFootprintText = [](std::string_view aFpText) -> int
    {
        const std::string s = LowerAscii(StripLibPrefix(aFpText));
        if (s.rfind("r_", 0) == 0 || s.rfind("c_", 0) == 0 || s.rfind("l_", 0) == 0 ||
            s.rfind("fb_", 0) == 0 || s.rfind("sod", 0) == 0 || s.rfind("d_sod", 0) == 0 ||
            s.rfind("sma", 0) == 0 || s.rfind("smb", 0) == 0 || s.rfind("smc", 0) == 0 ||
            s.rfind("led_0", 0) == 0 || s.rfind("led_1", 0) == 0)
            return 2;
        if (s == "sot-23" || s == "sot-323" || s == "sot-223")
            return 3;
        static const char* kICPrefixes[] = {
            "lqfp-", "tqfp-", "qfp-", "qfn-", "vqfn-", "wqfn-", "dfn-", "soic-", "sop-",
            "tssop-", "ssop-", "msop-", "vssop-", "esop-", "sot-23-", "bga-"
        };
        for (const char* pfx : kICPrefixes)
        {
            const std::size_t pos = s.find(pfx);
            if (pos != std::string::npos)
            {
                const char* numStart = s.c_str() + pos + std::strlen(pfx);
                char*       endPtr   = nullptr;
                const long  n        = std::strtol(numStart, &endPtr, 10);
                if (endPtr != numStart && n >= 2 && n <= 2000)
                    return static_cast<int>(n);
            }
        }
        return 0;
    };

    std::string partSymRefPfx;
    int         partPinCount = 0;
    if (const auto* symRec = db.FindSymbol(p->symbol_lib_id))
    {
        partSymRefPfx = symRec->reference_prefix;
        partPinCount  = symRec->pin_count;
    }
    if (partPinCount <= 0)
    {
        if (const auto* fpRec = db.FindFootprint(p->footprint_id))
            partPinCount = fpRec->pin_count;
    }
    if (partPinCount <= 0)
    {
        partPinCount = inferPinCountFromFootprintText(p->footprint_id.empty() ? p->package_code : p->footprint_id);
    }
    const std::string targetFam = extractCanonicalRefFamily(partSymRefPfx, p->symbol_lib_id, p->category);

    std::vector<std::string> mismatchLines;
    for (const auto& c : listArr)
    {
        if (!c.is_object() || !c.value("is_selected", false))
            continue;

        const std::string cRef   = c.value("ref", std::string());
        const std::string cLibId = c.value("lib_id", std::string());
        const std::string cFp    = c.value("footprint", std::string());
        int               cPins  = c.value("pin_count", 0);
        std::string       cSymRefPfx;
        if (const auto* cSym = db.FindSymbol(cLibId))
        {
            cSymRefPfx = cSym->reference_prefix;
            if (cPins <= 0) cPins = cSym->pin_count;
        }
        if (cPins <= 0 && !cFp.empty())
        {
            if (const auto* cFpRec = db.FindFootprint(cFp))
                cPins = cFpRec->pin_count;
            if (cPins <= 0)
                cPins = inferPinCountFromFootprintText(cFp);
        }

        const std::string cFam = extractCanonicalRefFamily(cRef.empty() ? cSymRefPfx : cRef, cLibId, {});
        const bool famMismatch = (!cFam.empty() && !targetFam.empty() && cFam != targetFam);
        // Allow +1 pad tolerance solely for exposed thermal pad (EP) variants of same pin-count IC
        const bool pinMismatch = (cPins > 0 && partPinCount > 0 &&
                                  cPins != partPinCount &&
                                  !(cFam == targetFam && partPinCount == cPins + 1 && cPins >= 6));

        if (famMismatch || pinMismatch)
        {
            std::string desc = "• " + (cRef.empty() ? cLibId : cRef) + " (当前: ";
            if (!cFam.empty()) desc += cFam + " 类";
            if (cPins > 0) desc += (cFam.empty() ? "" : " / ") + std::to_string(cPins) + " 引脚";
            desc += ")  →  目标物料 " + (!p->lcsc_part.empty() ? p->lcsc_part : p->part_id) +
                    " (" + p->value + " · ";
            if (!targetFam.empty()) desc += targetFam + " 类";
            if (partPinCount > 0) desc += (targetFam.empty() ? "" : " / ") + std::to_string(partPinCount) + " 引脚";
            desc += ")";
            mismatchLines.push_back(std::move(desc));
        }
    }

    if (!mismatchLines.empty())
    {
        std::string detailMsg = "检测到选中原理图符号与待套用物料在器件类型或引脚数上不兼容：\n\n";
        const std::size_t showCnt = std::min<std::size_t>(mismatchLines.size(), 5);
        for (std::size_t i = 0; i < showCnt; ++i)
        {
            detailMsg += mismatchLines[i] + "\n";
        }
        if (mismatchLines.size() > showCnt)
        {
            detailMsg += "… 等共 " + std::to_string(mismatchLines.size()) + " 个不匹配器件\n";
        }
        detailMsg += "\n强行套用将覆盖原理图符号的数值、封装与 BOM 料号，可能导致网表引脚无法对应焊盘。确定仍要继续套用吗？";

        SequoiaActionDialogSpec cfg;
        cfg.title             = "器件类型 / 引脚数不兼容确认";
        cfg.message           = detailMsg;
        cfg.icon              = SequoiaDialogIcon::Warning;
        cfg.primary_label     = "仍要强制套用";
        cfg.primary_variant   = MacButtonVariant::DangerSoft;
        cfg.cancel_label      = "取消套用";
        cfg.default_to_cancel = true;
        const auto confirmRes = ShowSequoiaActionDialog(this, cfg);
        if (confirmRes.action != SequoiaDialogAction::Primary)
        {
            setStatusMessage(Wx("已取消跨类型/跨引脚数物料套用"));
            return;
        }
    }

    const std::string resolvedFp = m_host->ProvisionDatabaseFootprintForActiveProject(p->footprint_id);
    nlohmann::json    updates    = nlohmann::json::array();
    for (const auto& c : listArr)
    {
        if (c.is_object() && c.value("is_selected", false))
        {
            updates.push_back({
                {"uuid", c.value("uuid", "")},
                {"ref", c.value("ref", "")},
                {"value", p->value},
                {"footprint", resolvedFp.empty() ? p->footprint_id : resolvedFp},
                {"lcsc_part", p->lcsc_part},
                {"mpn", p->mpn},
                {"manufacturer", p->manufacturer},
                {"package_code", p->package_code},
                {"specs", p->specs},
                {"part_id", p->part_id},
            });
        }
    }
    if (updates.empty())
    {
        setStatusMessage(Wx("请先在原理图中选中器件"), true);
        return;
    }
    int n = 0;
    if (m_host->BatchUpdateActiveSchematicComponentsJson(updates, "套用物料 " + p->part_id, &n))
    {
        reloadSchematicRows();
        setStatusMessage(Wx("已套用至 " + std::to_string(n) + " 个原理图器件"));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::placeSelectedPartOnSchematicCanvas(bool aBatchAllUnits)
{
    if (!m_host || m_selectedPartId.empty()) return;
    const bool stepAll = (!aBatchAllUnits) && (m_partSymbolMaxUnits > 1) && (m_partSymbolUnit == 1);
    if (m_host->PlaceDatabasePartInSchematic(m_selectedPartId, false, m_partSymbolUnit, stepAll, aBatchAllUnits))
    {
        setStatusMessage(Wx(aBatchAllUnits ? "已在原理图并排放置全部分区" : "已在原理图发起交互放置"));
        if (!aBatchAllUnits && m_mode == Mode::Studio && IsShown())
        {
            Hide();
            m_host->NotifyPartsLibraryWindowHidden();
        }
    }
}

void LIXTEEN_PARTS_DB_DIALOG::placeSelectedPartOnPcbCanvas()
{
    if (!m_host || m_selectedPartId.empty()) return;
    const auto* p = m_host->GetPartsDatabase().FindPart(m_selectedPartId);
    if (!p || p->footprint_id.empty())
    {
        setStatusMessage(Wx("当前器件未绑定封装"), true);
        return;
    }
    const auto* fp = m_host->GetPartsDatabase().FindFootprint(p->footprint_id);
    const std::string fpid = (fp && !fp->kicad_fpid.empty()) ? fp->kicad_fpid : p->footprint_id;
    if (m_host->PlaceGlobalFootprintInPcb(fpid, p->value, p->part_id, p->lcsc_part, p->mpn, p->manufacturer))
    {
        setStatusMessage(Wx("已在 PCB 发起交互放置: " + fpid));
        if (m_mode == Mode::Studio && IsShown())
        {
            Hide();
            m_host->NotifyPartsLibraryWindowHidden();
        }
    }
    else
    {
        setStatusMessage(Wx("请先打开 PCB 编辑器"), true);
    }
}

}  // namespace lixteen::wb
