#include "kicad_wb/parts_db/parts_db_internal.h"
#include "lixteen/library/ipc7351_wizard.h"

namespace lixteen::wb
{
using namespace lixteen::wb::parts_db_detail;

// ============================================================================
// Global Symbols Tab Implementation
// ============================================================================
void LIXTEEN_PARTS_DB_DIALOG::rebuildGlobalSymbolList()
{
    if (!m_host) return;
    library::SymbolFilterQuery q;
    q.search_query    = m_symQuery;
    q.category        = m_symCategory;
    q.multi_unit_only = m_symMultiUnitOnly;
    auto rawSyms = m_host->GetPartsDatabase().QuerySymbols(q);
    m_filteredSymbols.clear();
    m_filteredSymbols.reserve(rawSyms.size());
    std::error_code ec;
    const auto      canonUserRoot = std::filesystem::weakly_canonical(m_host->GetUserLibraryRoot(), ec);
    for (auto& s : rawSyms)
    {
        const std::string nickLow = LowerAscii(s.lib_nick.empty() ? ExtractLibNick(s.symbol_id) : s.lib_nick);
        if (s.source_kind != "builtin" && nickLow.size() > 6 &&
            nickLow.compare(nickLow.size() - 6, 6, "_agent") == 0)
        {
            continue;
        }
        if (s.source_kind != "builtin" && !s.disk_sym_lib_path.empty() && !std::filesystem::exists(s.disk_sym_lib_path, ec))
        {
            const auto canonSym = std::filesystem::weakly_canonical(s.disk_sym_lib_path, ec);
            if (PathToUtf8(canonSym).find(PathToUtf8(canonUserRoot)) == std::string::npos)
                continue;
        }
        m_filteredSymbols.push_back(std::move(s));
    }

    if (m_symListBox)
    {
        m_symListBox->RefreshCount();
        int keepSel = m_filteredSymbols.empty() ? wxNOT_FOUND : 0;
        if (!m_selectedSymId.empty())
        {
            for (size_t i = 0; i < m_filteredSymbols.size(); ++i)
                if (m_filteredSymbols[i].symbol_id == m_selectedSymId) { keepSel = static_cast<int>(i); break; }
        }
        m_symListBox->SetSelection(keepSel);
    }
    updateGlobalSymbolInspector();
}

void LIXTEEN_PARTS_DB_DIALOG::updateGlobalSymbolInspector()
{
    if (!m_host || !m_symListBox) return;
    const int sel = m_symListBox->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= m_filteredSymbols.size())
    {
        m_selectedSymId.clear();
        if (m_symInspTitle) m_symInspTitle->SetLabel(Wx("未命中符号"));
        if (m_symVerifyBadge) m_symVerifyBadge->SetBadge(Wx("未选择"), MacBadgeTone::Neutral, false);
        if (m_symInspUnitBar) m_symInspUnitBar->Hide();
        if (m_symInspMeta) m_symInspMeta->SetLabel(Wx("请调整筛选条件或新建符号"));
        if (m_symInspReuseLbl) m_symInspReuseLbl->SetLabel(wxEmptyString);
        if (m_symViewPartsBtn) m_symViewPartsBtn->Hide();
        if (m_symDeleteBtn) m_symDeleteBtn->Disable();
        if (m_symInspPreview) m_symInspPreview->SetPartSymbol(nullptr, 1);
        if (m_symInspCard) m_symInspCard->Layout();
        return;
    }

    const auto& rec  = m_filteredSymbols[static_cast<size_t>(sel)];
    m_selectedSymId  = rec.symbol_id;
    m_symPreviewUnit = 1;

    const std::string symPath = !rec.disk_sym_lib_path.empty()
                                    ? PathToUtf8(rec.disk_sym_lib_path)
                                    : m_host->ResolveGlobalSymbolLibPath(rec.symbol_id);
    if (m_symInspPreview)
    {
        const int maxUnits = m_symInspPreview->SetSymbolById(rec.symbol_id, rec.symbol_name, m_symPreviewUnit, symPath);
        if (m_symInspUnitBar && m_symInspUnitSizer)
        {
            SafeClearSizer(m_symInspUnitSizer);
            m_symInspUnitBtns.clear();
            if (maxUnits > 1)
            {
                const auto& uNames = m_symInspPreview->UnitNames();
                for (int u = 1; u <= maxUnits; ++u)
                {
                    std::string lbl = "Unit " + std::string(1, static_cast<char>('A' + u - 1));
                    if (static_cast<size_t>(u - 1) < uNames.size() && uNames[static_cast<size_t>(u - 1)].size() <= 16)
                        lbl = uNames[static_cast<size_t>(u - 1)];
                    auto* ub = new MacToolbarButton(m_symInspUnitBar, wxID_ANY, Wx(lbl),
                                                    MacIconId::None, MacButtonVariant::Capsule);
                    ub->SetMinHeightDip(20);
                    ub->SetActive(u == m_symPreviewUnit);
                    ub->ApplyTheme(m_dark);
                    ub->Bind(wxEVT_BUTTON, [this, u, recCopy = rec, symPath](wxCommandEvent&) {
                        m_symPreviewUnit = u;
                        for (size_t i = 0; i < m_symInspUnitBtns.size(); ++i)
                            m_symInspUnitBtns[i]->SetActive(static_cast<int>(i + 1) == m_symPreviewUnit);
                        if (m_symInspPreview)
                            m_symInspPreview->SetSymbolById(recCopy.symbol_id, recCopy.symbol_name, m_symPreviewUnit, symPath);
                    });
                    m_symInspUnitSizer->Add(ub, 0, wxRIGHT, FromDIP(4));
                    m_symInspUnitBtns.push_back(ub);
                }
            }
            m_symInspUnitBar->Show(maxUnits > 1);
        }
    }

    if (m_symInspTitle) m_symInspTitle->SetLabel(Wx(rec.display_name));
    if (m_symVerifyBadge)
        m_symVerifyBadge->SetBadge(Wx(VerifyStatusLabel(rec.verify_status)), VerifyBadgeTone(rec.verify_status), true);
    if (m_symRepartBtn) m_symRepartBtn->Show(rec.pin_count >= 8 || rec.unit_count > 1);
    if (m_symInspMeta)
    {
        std::string meta = rec.symbol_id + "  |  " + rec.reference_prefix + "  |  " +
                           std::to_string(rec.pin_count) + " Pin  |  " +
                           std::to_string((std::max)(1, rec.unit_count)) + " 分区";
        if (!rec.default_footprint_id.empty()) meta += "\n默认封装: " + rec.default_footprint_id;
        m_symInspMeta->SetLabel(Wx(meta));
    }
    if (m_symEditCard && m_symEditCard->IsShown() && !m_editingExistingSymId.empty())
    {
        m_editingExistingSymId = rec.symbol_id;
        if (m_edSymLibCtrl) m_edSymLibCtrl->SetValue(Wx(rec.lib_nick.empty() ? ExtractLibNick(rec.symbol_id) : rec.lib_nick));
        if (m_edSymNameCtrl) m_edSymNameCtrl->SetValue(Wx(rec.symbol_name));
        if (m_edSymDispCtrl) m_edSymDispCtrl->SetValue(Wx(rec.display_name));
        if (m_edSymPfxCtrl) m_edSymPfxCtrl->SetValue(Wx(rec.reference_prefix));
        if (m_edSymPinsCtrl) m_edSymPinsCtrl->SetValue(Wx(std::to_string((std::max)(1, rec.pin_count))));
        if (m_edSymDefFpCtrl) m_edSymDefFpCtrl->SetValue(Wx(rec.default_footprint_id));
        if (m_edSymDescCtrl) m_edSymDescCtrl->SetValue(Wx(rec.description));
    }

    const auto& db    = m_host->GetPartsDatabase();
    const auto  parts = db.FindPartsForSymbol(rec.symbol_id);
    std::string rTxt  = "复用此符号的器件 (" + std::to_string(parts.size()) + "):";
    const size_t lim  = (std::min<size_t>)(parts.size(), 5);
    for (size_t i = 0; i < lim; ++i)
        rTxt += "\n  • " + FormatCleanPartDisplayName(parts[i]) + "  [" + parts[i].package_code + "]  " + parts[i].lcsc_part;
    if (m_symInspReuseLbl) m_symInspReuseLbl->SetLabel(Wx(rTxt));
    if (m_symViewPartsBtn)
    {
        m_symViewPartsBtn->SetLabel(Wx("查看复用此符号的 " + std::to_string(parts.size()) + " 种器件 →"));
        m_symViewPartsBtn->Show();
    }
    if (m_symDeleteBtn) m_symDeleteBtn->Enable(true);
    if (m_symInspCard) m_symInspCard->Layout();
}

void LIXTEEN_PARTS_DB_DIALOG::toggleCustomSymbolCard(bool aCreateNew)
{
    if (!m_symEditCard) return;
    const bool showNow = aCreateNew ? true : !m_symEditCard->IsShown();
    if (showNow)
    {
        if (!aCreateNew && m_host && !m_selectedSymId.empty())
        {
            if (const auto* s = m_host->GetPartsDatabase().FindSymbol(m_selectedSymId))
            {
                m_editingExistingSymId = s->symbol_id;
                if (m_edSymLibCtrl)
                    m_edSymLibCtrl->SetValue(Wx(s->lib_nick.empty() ? ExtractLibNick(s->symbol_id) : s->lib_nick));
                if (m_edSymNameCtrl) m_edSymNameCtrl->SetValue(Wx(s->symbol_name));
                if (m_edSymDispCtrl) m_edSymDispCtrl->SetValue(Wx(s->display_name));
                if (m_edSymPfxCtrl) m_edSymPfxCtrl->SetValue(Wx(s->reference_prefix));
                if (m_edSymPinsCtrl) m_edSymPinsCtrl->SetValue(Wx(std::to_string((std::max)(1, s->pin_count))));
                if (m_edSymDefFpCtrl) m_edSymDefFpCtrl->SetValue(Wx(s->default_footprint_id));
                if (m_edSymDescCtrl) m_edSymDescCtrl->SetValue(Wx(s->description));
            }
        }
        else
        {
            m_editingExistingSymId.clear();
            std::string defLib = "LX_SYM_User";
            if (m_symCategory == "passive") defLib = "LX_SYM_Passive";
            else if (m_symCategory == "discrete") defLib = "LX_SYM_Discrete";
            else if (m_symCategory == "power_ic") defLib = "LX_SYM_PowerIC";
            else if (m_symCategory == "mcu_mpu") defLib = "LX_SYM_MCU_MPU";
            else if (m_symCategory == "analog_logic") defLib = "LX_SYM_Analog_Logic";
            else if (m_symCategory == "power_net") defLib = "LX_SYM_PowerNet";
            else if (m_symCategory == "crystal_clock" || m_symCategory == "connector_mech" || m_symCategory == "connector") defLib = "LX_SYM_Conn_Mech";
            if (m_edSymLibCtrl) m_edSymLibCtrl->SetValue(Wx(defLib));
            if (m_edSymNameCtrl) m_edSymNameCtrl->SetValue(Wx("MY_IC_8P"));
            if (m_edSymDispCtrl) m_edSymDispCtrl->SetValue(Wx("新建芯片符号"));
            if (m_edSymPfxCtrl) m_edSymPfxCtrl->SetValue(Wx("U"));
            if (m_edSymPinsCtrl) m_edSymPinsCtrl->SetValue(Wx("8"));
            if (m_edSymDefFpCtrl) m_edSymDefFpCtrl->SetValue(Wx("LX_FP_IC_Dual:SOIC-8_3.9x4.9_P1.27"));
            if (m_edSymDescCtrl) m_edSymDescCtrl->SetValue(wxEmptyString);
        }
    }
    else
    {
        m_editingExistingSymId.clear();
    }
    m_symEditCard->Show(showNow);
    if (m_symInspCard) m_symInspCard->Layout();
    if (m_globalSymPanel) m_globalSymPanel->Layout();
}

void LIXTEEN_PARTS_DB_DIALOG::saveCustomSymbolFromCard()
{
    if (!m_host || !m_edSymNameCtrl) return;
    library::SymbolRecord rec;
    const library::SymbolRecord* existing =
        m_editingExistingSymId.empty() ? nullptr : m_host->GetPartsDatabase().FindSymbol(m_editingExistingSymId);
    if (existing)
    {
        rec = *existing;
    }

    std::string libNick = TrimAscii(SafeUtf8(m_edSymLibCtrl ? m_edSymLibCtrl->GetValue() : wxString()));
    if (libNick.empty())
    {
        libNick = existing && !existing->lib_nick.empty() ? existing->lib_nick : "LX_SYM_User";
    }
    rec.lib_nick             = libNick;
    rec.symbol_name          = TrimAscii(SafeUtf8(m_edSymNameCtrl->GetValue()));
    rec.symbol_id            = libNick + ":" + rec.symbol_name;
    rec.display_name         = TrimAscii(SafeUtf8(m_edSymDispCtrl ? m_edSymDispCtrl->GetValue() : wxString()));
    rec.reference_prefix     = TrimAscii(SafeUtf8(m_edSymPfxCtrl ? m_edSymPfxCtrl->GetValue() : wxString("U")));
    long pins                = existing ? existing->pin_count : 8;
    if (m_edSymPinsCtrl) m_edSymPinsCtrl->GetValue().ToLong(&pins);
    rec.pin_count            = std::clamp(static_cast<int>(pins), 1, 512);
    rec.default_footprint_id = TrimAscii(SafeUtf8(m_edSymDefFpCtrl ? m_edSymDefFpCtrl->GetValue() : wxString()));
    rec.description          = TrimAscii(SafeUtf8(m_edSymDescCtrl ? m_edSymDescCtrl->GetValue() : wxString()));
    if (rec.category.empty())
    {
        rec.category = m_symCategory.empty() ? "user" : m_symCategory;
    }
    if (rec.archetype.empty()) rec.archetype = "ic";
    rec.source_kind = "user";

    std::string err;
    if (m_host->SaveAndSyncGlobalSymbolToDisk(rec, &err))
    {
        m_selectedSymId = rec.symbol_id;
        m_editingExistingSymId.clear();
        if (m_symEditCard) m_symEditCard->Hide();
        rebuildGlobalSymbolList();
        updateActiveTabLayout();
        setStatusMessage(Wx("已保存符号: " + rec.symbol_id));
    }
    else
    {
        setStatusMessage(Wx("保存失败: " + err), true);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::deleteSelectedGlobalSymbol()
{
    if (!m_host || m_selectedSymId.empty()) return;
    auto& db = m_host->GetPartsDatabase();
    const auto* sym = db.FindSymbol(m_selectedSymId);
    const std::string delId = m_selectedSymId;
    const std::string libNick = sym ? sym->lib_nick : ExtractLibNick(delId);
    const int reuseCnt = db.CountPartsUsingSymbol(delId);
    const bool isBuiltin = sym && sym->source_kind == "builtin";

    std::string msg = "确认删除全局符号「" + delId + "」吗？";
    if (reuseCnt > 0)
        msg += "\n当前有 " + std::to_string(reuseCnt) + " 种器件引用该符号（器件本身保留，需后续重新指定符号）。";
    if (isBuiltin)
        msg += "\n（这是内置标准符号，删除后重启不会复活，可随时在右上角「库路径→恢复默认内置库」中还原。）";
    if (!ShowLixteenConfirmDialog(this, m_host, "删除全局符号", msg, "确认删除", true))
        return;

    std::string err;
    if (db.DeleteGlobalSymbol(delId, &err, m_host->GetUserLibraryRoot()))
    {
        m_selectedSymId.clear();
        if (!libNick.empty()) m_host->SyncAndBroadcastLibraryMutation(libNick, true, false);
        rebuildGlobalSymbolList();
        updateActiveTabLayout();
        setStatusMessage(Wx("已删除全局符号: " + delId));
    }
    else
    {
        setStatusMessage(Wx("删除失败: " + err), true);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::jumpToPartsReusingSymbol(const std::string& aSymId)
{
    if (IsBeingDeleted()) return;
    const std::string symId = aSymId;
    m_partQuery.clear();
    m_partCategory.clear();
    m_partFavOnly = false;
    m_partPackageFilter.clear();
    m_partFootprintReuseFilter.clear();
    m_partSymbolReuseFilter = symId;
    if (m_partSearchCtrl) m_partSearchCtrl->ChangeValue(wxEmptyString);
    rebuildCategoryTree();
    SelectMainTab(1);
    rebuildDynamicCategoryFilters();
    rebuildPartList();
    setStatusMessage(Wx("已筛选复用符号「" + symId + "」的器件"));
}

void LIXTEEN_PARTS_DB_DIALOG::createNewPartReusingSymbol(const library::SymbolRecord& aSym)
{
    SelectMainTab(1);
    m_selectedPartId.clear();
    m_partEditMode = true;
    updatePartInspectorEditMode();
    if (m_edPartIdCtrl) m_edPartIdCtrl->SetValue(Wx("USR_" + aSym.symbol_name + "_NEW"));
    const std::string cat = (aSym.category == "passive") ? "resistor" :
                            (aSym.category == "connector") ? "connector_mech" :
                            (aSym.category.empty() || aSym.category == "user") ? "power_ic" : aSym.category;
    if (m_edPartCatCtrl) m_edPartCatCtrl->SetValue(Wx(cat + "|" + aSym.symbol_id));
    if (m_edPartValCtrl) m_edPartValCtrl->SetValue(Wx(aSym.symbol_name));
    if (m_edPartFpCtrl) m_edPartFpCtrl->SetValue(Wx(aSym.default_footprint_id));
    if (m_edPartLcscCtrl) m_edPartLcscCtrl->SetValue(Wx("C"));
    if (m_edPartMpnCtrl) m_edPartMpnCtrl->SetValue(wxEmptyString);
    if (m_edPartMfrCtrl) m_edPartMfrCtrl->SetValue(wxEmptyString);
    if (m_edPartSpecsCtrl) m_edPartSpecsCtrl->SetValue(wxEmptyString);
    setStatusMessage(Wx("已绑定符号 " + aSym.symbol_id + "，请填写参数后保存"));
}

// ============================================================================
// Global Footprints Tab Implementation (Dynamic Facets + 3D Management)
// ============================================================================
void LIXTEEN_PARTS_DB_DIALOG::rebuildFootprintDynamicFacets()
{
    if (!m_host || !m_fpFacetRowPanel || !m_fpFacetRowSizer) return;

    constexpr std::size_t kMaxFpDynFacets = 6;
    const MacThemePalette pal             = GetMacPalette(m_dark);

    struct FamOpt { const char* id; const char* lbl; };
    static const FamOpt kFams[] = {
        {"", "全部封装族"}, {"chip", "片式阻容感"}, {"power_ind", "功率电感"},
        {"sot_sod", "SOT / 分立"}, {"soic_tssop", "SOP / TSSOP"},
        {"qfn_qfp", "QFN / QFP / BGA"}, {"connector", "连接器"}, {"crystal_sw", "晶振 / 按键"}
    };

    wxWindowUpdateLocker locker(m_fpFacetRowPanel);
    bool                 layoutDirty = false;

    // Create persistent facet controls once (zero HWND destruction/creation on subsequent searches!)
    if (!m_fpFamilyBtn)
    {
        layoutDirty = true;

        m_fpCompKindBtn = new MacToolbarButton(m_fpFacetRowPanel, wxID_ANY, wxEmptyString,
                                               MacIconId::None, MacButtonVariant::Capsule);
        m_fpCompKindBtn->SetMinHeightDip(24);
        m_fpCompKindBtn->SetToolTip(Wx("当前按器件类型仅显示匹配的封装；点击可切换显示全部封装库"));
        m_fpCompKindBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_fpCompFilter.strict_enabled = !m_fpCompFilter.strict_enabled;
            PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                self->rebuildFootprintDynamicFacets();
                self->rebuildFootprintList();
            });
        });
        m_fpFacetRowSizer->Add(m_fpCompKindBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));

        m_fpFamilyBtn = new MacToolbarButton(m_fpFacetRowPanel, wxID_ANY, Wx("封装族: 全部"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        m_fpFamilyBtn->SetHasDropdown(true);
        m_fpFamilyBtn->SetMinHeightDip(24);
        wxWeakRef<MacToolbarButton> weakFam(m_fpFamilyBtn);
        m_fpFamilyBtn->Bind(wxEVT_BUTTON, [this, weakFam](wxCommandEvent&) {
            if (!weakFam || IsBeingDeleted()) return;
            std::vector<LixteenMenuEntry> items;
            for (const auto& f : kFams)
            {
                LixteenMenuEntry e;
                e.label           = Wx(f.lbl);
                e.checkable       = true;
                e.radio           = true;
                e.checked         = (m_fpFamily == f.id);
                std::string famId = f.id;
                e.action          = [this, famId]() {
                    m_fpFamily = famId;
                    PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                        self->rebuildFootprintDynamicFacets();
                        self->rebuildFootprintList();
                    });
                };
                items.push_back(std::move(e));
            }
            ShowLixteenPopupMenu(weakFam.get(), items, wxPoint(0, weakFam->GetSize().y + 2));
        });
        m_fpFacetRowSizer->Add(m_fpFamilyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));

        m_fpDynFacetBtns.clear();
        m_fpDynFacetBtns.reserve(kMaxFpDynFacets);
        for (std::size_t slotIdx = 0; slotIdx < kMaxFpDynFacets; ++slotIdx)
        {
            auto* btn = new MacToolbarButton(m_fpFacetRowPanel, wxID_ANY, wxEmptyString,
                                             MacIconId::None, MacButtonVariant::Capsule);
            btn->SetMinHeightDip(24);
            btn->Hide();
            wxWeakRef<MacToolbarButton> weakBtn(btn);
            btn->Bind(wxEVT_BUTTON, [this, weakBtn, slotIdx](wxCommandEvent&) {
                if (!weakBtn || IsBeingDeleted() || slotIdx >= m_fpActiveFacets.size()) return;
                const auto fg = m_fpActiveFacets[slotIdx];
                if (fg.key == "has_3d")
                {
                    m_fpHas3dOnly = !m_fpHas3dOnly;
                    PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                        self->rebuildFootprintDynamicFacets();
                        self->rebuildFootprintList();
                    });
                    return;
                }
                std::vector<LixteenMenuEntry> items;
                auto addChoice = [&](const std::string& val, const std::string& lbl, const std::string& hint, bool isSel) {
                    LixteenMenuEntry e;
                    e.label        = Wx(lbl);
                    e.shortcutHint = Wx(hint);
                    e.checkable    = true;
                    e.radio        = true;
                    e.checked      = isSel;
                    e.action       = [this, key = fg.key, val]() {
                        if (key == "pin_count")
                        {
                            const int pv = val.empty() ? 0 : std::atoi(val.c_str());
                            m_fpPinMin = pv;
                            m_fpPinMax = pv;
                        }
                        else if (key == "pitch_mm") m_fpPitchMm = val.empty() ? 0.0 : std::atof(val.c_str());
                        else if (key == "height_mm") m_fpMaxHeightMm = val.empty() ? 0.0 : std::atof(val.c_str());
                        PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                            self->rebuildFootprintDynamicFacets();
                            self->rebuildFootprintList();
                        });
                    };
                    items.push_back(std::move(e));
                };

                const bool noneActive = (fg.key == "pin_count" && m_fpPinMin <= 0) ||
                                        (fg.key == "pitch_mm" && m_fpPitchMm <= 0.01) ||
                                        (fg.key == "height_mm" && m_fpMaxHeightMm <= 0.01);
                addChoice("", "全部 (" + fg.label + ")", "", noneActive);
                for (size_t i = 0; i < fg.options.size() && i < 40; ++i)
                {
                    const auto& opt = fg.options[i];
                    bool isSel = false;
                    if (fg.key == "pin_count") isSel = (m_fpPinMin > 0 && m_fpPinMin == std::atoi(opt.value.c_str()));
                    else if (fg.key == "pitch_mm") isSel = (m_fpPitchMm > 0.01 && std::abs(m_fpPitchMm - std::atof(opt.value.c_str())) < 0.01);
                    else if (fg.key == "height_mm") isSel = (m_fpMaxHeightMm > 0.01 && std::abs(m_fpMaxHeightMm - std::atof(opt.value.c_str())) < 0.01);
                    addChoice(opt.value, opt.label, std::to_string(opt.count), isSel);
                }
                ShowLixteenPopupMenu(weakBtn.get(), items, wxPoint(0, weakBtn->GetSize().y + 2));
            });
            m_fpFacetRowSizer->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(4));
            m_fpDynFacetBtns.push_back(btn);
        }

        m_fpHintPinBtn = new MacToolbarButton(m_fpFacetRowPanel, wxID_ANY, wxEmptyString,
                                              MacIconId::None, MacButtonVariant::TintedAccent);
        m_fpHintPinBtn->SetMinHeightDip(24);
        m_fpHintPinBtn->Hide();
        m_fpHintPinBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_hintPinCount <= 0) return;
            if (m_fpPinMin == m_hintPinCount && m_fpPinMax == m_hintPinCount)
            {
                m_fpPinMin = 0;
                m_fpPinMax = 0;
            }
            else
            {
                m_fpPinMin = m_hintPinCount;
                m_fpPinMax = m_hintPinCount;
            }
            PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                self->rebuildFootprintDynamicFacets();
                self->rebuildFootprintList();
            });
        });
        m_fpFacetRowSizer->Add(m_fpHintPinBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(5));

        m_fpResetBtn = new MacToolbarButton(m_fpFacetRowPanel, wxID_ANY, Wx("重置"),
                                            MacIconId::None, MacButtonVariant::Ghost);
        m_fpResetBtn->SetMinHeightDip(24);
        m_fpResetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            PostToUiIfAlive(m_uiAlive, this, [](LIXTEEN_PARTS_DB_DIALOG* self) {
                self->m_searchDebounceTimer.Stop();
                self->m_pendingSearchMask &= ~1u;
                self->m_fpQuery.clear();
                self->m_fpMount.clear();
                self->m_fpFamily.clear();
                self->m_fpDensity     = "N";
                self->m_fpPinMin      = 0;
                self->m_fpPinMax      = 0;
                self->m_fpPitchMm     = 0.0;
                self->m_fpMaxHeightMm = 0.0;
                self->m_fpHas3dOnly   = false;
                if (!self->m_fpCompFilter.component_kind.empty())
                {
                    self->m_fpCompFilter.strict_enabled = true;
                }
                if (self->m_fpSearchCtrl) self->m_fpSearchCtrl->ChangeValue(wxEmptyString);
                if (self->m_fpMountSeg) self->m_fpMountSeg->SetSelectedIndex(0);
                if (self->m_fpDensitySeg) self->m_fpDensitySeg->SetSelectedIndex(0);
                self->rebuildFootprintDynamicFacets();
                self->rebuildFootprintList();
            });
        });
        m_fpFacetRowSizer->Add(m_fpResetBtn, 0, wxALIGN_CENTER_VERTICAL | wxBOTTOM, FromDIP(4));
    }

    auto syncBtnState = [&](MacToolbarButton* btn, bool show, const wxString& wantLbl, bool active, bool hasDrop) {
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
        btn->SetHasDropdown(hasDrop);
        btn->SetBackgroundColour(pal.chromeBg);
        btn->SetActive(active);
        btn->ApplyTheme(m_dark);
    };

    // 1. Strict Component-Type Capsule Toggle (e.g. "仅电容封装 (C1)")
    {
        const std::string kindZh = library::FootprintComponentKindLabelZh(m_fpCompFilter.component_kind);
        const bool        showCk = !kindZh.empty();
        wxString          ckLbl;
        if (showCk)
        {
            std::string txt = "仅" + kindZh;
            if (!m_fpCompFilter.ref.empty()) txt += " (" + m_fpCompFilter.ref + ")";
            ckLbl = Wx(txt);
        }
        syncBtnState(m_fpCompKindBtn, showCk, ckLbl, m_fpCompFilter.strict_enabled, false);
    }

    // 2. Family dropdown
    {
        std::string curLbl = "封装族: 全部";
        for (const auto& f : kFams)
            if (m_fpFamily == f.id && f.id[0] != '\0') curLbl = std::string("封装族: ") + f.lbl;
        syncBtnState(m_fpFamilyBtn, true, Wx(curLbl), !m_fpFamily.empty(), true);
    }

    // 3. Dynamic facets from DB (pin_count, pitch_mm, height_mm, has_3d)
    library::FootprintFilterQuery scopeQ;
    scopeQ.package_family = m_fpFamily;
    scopeQ.search_query   = m_fpQuery;
    scopeQ.global_only    = (m_mode == Mode::Studio);
    scopeQ.comp_filter    = m_fpCompFilter;
    const auto facets     = m_host->GetPartsDatabase().ComputeFootprintFacets(scopeQ);

    m_fpActiveFacets.clear();
    for (const auto& fg : facets)
    {
        if (fg.key == "mount_type" || fg.key == "density_tier" || fg.options.empty()) continue;
        if (m_fpActiveFacets.size() < m_fpDynFacetBtns.size())
        {
            m_fpActiveFacets.push_back(fg);
        }
    }

    for (std::size_t i = 0; i < m_fpDynFacetBtns.size(); ++i)
    {
        if (i >= m_fpActiveFacets.size())
        {
            syncBtnState(m_fpDynFacetBtns[i], false, wxEmptyString, false, false);
            continue;
        }
        const auto& fg = m_fpActiveFacets[i];
        std::string activeLbl;
        bool        isAct = false;
        if (fg.key == "pin_count" && m_fpPinMin > 0)
        {
            activeLbl = (m_fpPinMin == m_fpPinMax) ? (std::to_string(m_fpPinMin) + "P")
                                                   : (std::to_string(m_fpPinMin) + "-" + std::to_string(m_fpPinMax) + "P");
            isAct = true;
        }
        else if (fg.key == "pitch_mm" && m_fpPitchMm > 0.01)
        {
            activeLbl = FormatMm(m_fpPitchMm) + "mm";
            isAct = true;
        }
        else if (fg.key == "height_mm" && m_fpMaxHeightMm > 0.01)
        {
            activeLbl = "≤" + FormatMm(m_fpMaxHeightMm) + "mm";
            isAct = true;
        }
        else if (fg.key == "has_3d" && m_fpHas3dOnly)
        {
            activeLbl = "含3D";
            isAct = true;
        }
        syncBtnState(m_fpDynFacetBtns[i],
                     true,
                     Wx(isAct ? (fg.label + ": " + activeLbl) : fg.label),
                     isAct,
                     fg.key != "has_3d");
    }

    // 4. Hint pin quick filter + Reset
    syncBtnState(m_fpHintPinBtn,
                 m_hintPinCount > 0,
                 m_hintPinCount > 0 ? Wx("匹配 " + std::to_string(m_hintPinCount) + "P") : wxString(),
                 m_hintPinCount > 0 && m_fpPinMin == m_hintPinCount && m_fpPinMax == m_hintPinCount,
                 false);
    syncBtnState(m_fpResetBtn, true, Wx("重置"), false, false);

    if (layoutDirty)
    {
        m_fpFacetRowPanel->Layout();
        if (m_globalFpPanel) m_globalFpPanel->Layout();
    }
}

void LIXTEEN_PARTS_DB_DIALOG::rebuildFootprintList()
{
    if (!m_host) return;
    library::FootprintFilterQuery q;
    q.search_query   = m_fpQuery;
    q.mount_type     = m_fpMount;
    q.package_family = m_fpFamily;
    q.min_pin_count  = m_fpPinMin;
    q.max_pin_count  = m_fpPinMax;
    q.pitch_mm       = m_fpPitchMm;
    q.density_tier   = m_fpDensity;
    q.max_height_mm  = m_fpMaxHeightMm;
    q.has_3d_only    = m_fpHas3dOnly;
    q.sort_mode      = m_fpSortMode;
    q.global_only    = (m_mode == Mode::Studio);
    q.comp_filter    = m_fpCompFilter;
    auto rawFps = m_host->GetPartsDatabase().QueryFootprints(q);
    m_filteredFootprints.clear();
    m_filteredFootprints.reserve(rawFps.size());
    for (auto& f : rawFps)
    {
        const std::string nickLow = LowerAscii(ExtractLibNick(f.kicad_fpid));
        if (f.source_kind != "builtin" && nickLow.size() > 6 &&
            nickLow.compare(nickLow.size() - 6, 6, "_agent") == 0)
        {
            continue;
        }
        m_filteredFootprints.push_back(std::move(f));
    }

    if (m_fpListBox)
    {
        m_fpListBox->RefreshCount();
        int targetIdx = 0;
        const std::string targetMatch = !m_selectedFpId.empty() ? m_selectedFpId : m_initialFpid;
        if (!targetMatch.empty())
        {
            const std::string lowT = LowerAscii(targetMatch);
            for (std::size_t i = 0; i < m_filteredFootprints.size(); ++i)
            {
                if (LowerAscii(m_filteredFootprints[i].footprint_id) == lowT ||
                    LowerAscii(m_filteredFootprints[i].kicad_fpid) == lowT ||
                    LowerAscii(m_filteredFootprints[i].standard_code) == lowT)
                {
                    targetIdx = static_cast<int>(i);
                    break;
                }
            }
        }
        m_fpListBox->SetSelection(m_filteredFootprints.empty() ? wxNOT_FOUND : targetIdx);
    }
    updateFootprintInspector();
}

std::string LIXTEEN_PARTS_DB_DIALOG::GetSelectedFootprintId() const
{
    if (!m_selectedFpId.empty()) return m_selectedFpId;
    if (!m_fpListBox) return {};
    const int sel = m_fpListBox->GetSelection();
    if (sel >= 0 && static_cast<std::size_t>(sel) < m_filteredFootprints.size())
        return m_filteredFootprints[static_cast<std::size_t>(sel)].footprint_id;
    return {};
}

int LIXTEEN_PARTS_DB_DIALOG::GetPreviewPadCount() const
{
    return m_fpPreview ? m_fpPreview->GetPadCount() : 0;
}

void LIXTEEN_PARTS_DB_DIALOG::updateFootprintInspector()
{
    if (!m_host || !m_fpListBox) return;
    const int sel = m_fpListBox->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredFootprints.size())
    {
        m_selectedFpId.clear();
        if (m_fpInspTitle) m_fpInspTitle->SetLabel(Wx("未命中封装"));
        if (m_fpVerifyBadge) m_fpVerifyBadge->SetBadge(Wx("未选择"), MacBadgeTone::Neutral, false);
        if (m_fpDensityBadge) m_fpDensityBadge->Hide();
        if (m_fpVariantSeg) m_fpVariantSeg->Enable(false);
        if (m_fpInspMeta) m_fpInspMeta->SetLabel(Wx("请放宽筛选条件"));
        if (m_fpInspPartsLbl) m_fpInspPartsLbl->SetLabel(wxEmptyString);
        if (m_fpViewPartsBtn) m_fpViewPartsBtn->Hide();
        if (m_fpDeleteBtn) m_fpDeleteBtn->Disable();
        if (m_fpPreview) m_fpPreview->SetData(nullptr, library::FootprintPreviewGeometry{});
        if (m_fpInspCard) m_fpInspCard->Layout();
        return;
    }

    const auto& rec = m_filteredFootprints[static_cast<size_t>(sel)];
    updateFootprintInspectorForRecord(rec);
}

void LIXTEEN_PARTS_DB_DIALOG::updateFootprintInspectorForRecord(const library::FootprintRecord& aRec)
{
    if (!m_host) return;
    const auto& rec = aRec;
    m_selectedFpId  = rec.footprint_id;

    auto&             db       = m_host->GetPartsDatabase();
    const std::string tier     = library::ExtractFootprintDensityTier(rec.footprint_id);
    const bool        isHd     = (tier == "HD") || (rec.density_tier == "HD");
    const std::string oppTier  = isHd ? "N" : "HD";
    const std::string oppId    = library::ApplyFootprintDensitySuffix(rec.footprint_id, oppTier);
    const bool        hasOpp   = (db.FindFootprint(oppId) != nullptr);

    const auto geom = db.GetFootprintPreview(rec.footprint_id);
    if (m_fpPreview) m_fpPreview->SetData(&rec, geom);
    if (m_fpInspTitle)
    {
        std::string titleTxt = rec.standard_code;
        if (isHd && titleTxt.find("_HD") == std::string::npos)
            titleTxt += " · HD";
        m_fpInspTitle->SetLabel(Wx(titleTxt));
    }
    if (m_fpDensityBadge)
    {
        m_fpDensityBadge->Show();
        m_fpDensityBadge->SetBadge(Wx(isHd ? "高密 HD" : "标准 N"),
                                   isHd ? MacBadgeTone::Warning : MacBadgeTone::Accent,
                                   false);
    }
    if (m_fpVariantSeg)
    {
        m_fpVariantSeg->SetSelectedIndex(isHd ? 1 : 0);
        m_fpVariantSeg->Enable(true);
        m_fpVariantSeg->SetToolTip(Wx(hasOpp
            ? (isHd ? "当前仅此封装为「高密 HD」；点击左侧「标准 N」仅切回此封装标准版，不影响左侧列表"
                    : "当前仅此封装为「标准 N」；点击右侧「高密 HD」仅切换此封装为高密版，不影响左侧列表")
            : (isHd ? "当前为「高密 HD」（此封装暂无标准 N 变体）"
                    : "当前为「标准 N」（此封装暂无高密 HD 变体）")));
    }
    if (m_fpVerifyBadge)
        m_fpVerifyBadge->SetBadge(Wx(VerifyStatusLabel(rec.verify_status)), VerifyBadgeTone(rec.verify_status), true);

    std::string meta = rec.kicad_fpid + "\n" +
                       std::to_string(rec.pin_count) + "P  |  " +
                       (isHd ? "当前预览/放置: 高密 _HD" : "当前预览/放置: 标准 N");
    if (rec.body_z_mm > 0.01) meta += "  |  高度 " + FormatMm(rec.body_z_mm) + "mm";
    if (!rec.model_3d_path.empty()) meta += "\n3D: " + PathToUtf8(rec.model_3d_path.filename());
    if (m_fpInspMeta) m_fpInspMeta->SetLabel(Wx(meta));
    if (m_fpNewCard && m_fpNewCard->IsShown() && !m_editingExistingFpId.empty())
    {
        m_editingExistingFpId = rec.footprint_id;
        std::string libNick   = ExtractLibNick(rec.kicad_fpid);
        if (libNick.empty()) libNick = "LX_FP_User";
        if (m_newFpLibCtrl) m_newFpLibCtrl->SetValue(Wx(libNick));
        if (m_newFpCodeCtrl) m_newFpCodeCtrl->SetValue(Wx(rec.footprint_id));
        if (m_newFpDispCtrl) m_newFpDispCtrl->SetValue(Wx(rec.display_name));
        if (m_newFpFamilyCtrl) m_newFpFamilyCtrl->SetValue(Wx(rec.package_family));
        if (m_newFpPinsCtrl) m_newFpPinsCtrl->SetValue(Wx(std::to_string(rec.pin_count)));
        if (m_newFpPitchCtrl) m_newFpPitchCtrl->SetValue(Wx(FormatMm(rec.pitch_mm)));
        if (m_newFpSizeCtrl) m_newFpSizeCtrl->SetValue(Wx(FormatMm(rec.body_w_mm) + "x" + FormatMm(rec.body_h_mm)));
    }

    const auto parts = db.FindPartsForFootprint(rec.footprint_id);
    std::string relTxt = "复用此封装的器件 (" + std::to_string(parts.size()) + "):";
    const std::size_t lim = (std::min<std::size_t>)(parts.size(), 4);
    for (std::size_t i = 0; i < lim; ++i)
        relTxt += "\n  • " + FormatCleanPartDisplayName(parts[i]) + "  [" + parts[i].lcsc_part + "]";
    if (m_fpInspPartsLbl) m_fpInspPartsLbl->SetLabel(Wx(relTxt));
    if (m_fpViewPartsBtn)
    {
        m_fpViewPartsBtn->SetLabel(Wx("查看复用此封装的 " + std::to_string(parts.size()) + " 种器件 →"));
        m_fpViewPartsBtn->Show();
    }
    if (m_fpPlacePcbBtn)
        m_fpPlacePcbBtn->SetToolTip(Wx("直接放置当前密度变体: " + rec.kicad_fpid));
    if (m_fpApplyBtn)
        m_fpApplyBtn->SetToolTip(Wx("套用当前密度变体: " + rec.kicad_fpid));
    if (m_fpDeleteBtn) m_fpDeleteBtn->Enable(true);
    if (m_fpUnbind3dBtn) m_fpUnbind3dBtn->Enable(!rec.model_3d_path.empty());
    if (m_fpInspCard) m_fpInspCard->Layout();
}

void LIXTEEN_PARTS_DB_DIALOG::applySelectedFootprintOrPick()
{
    if (!m_host) return;
    std::string targetFpId = m_selectedFpId;
    if (m_mode == Mode::FootprintPicker && m_activeTab == 1 && !m_selectedPartId.empty())
    {
        if (const auto* p = m_host->GetPartsDatabase().FindPart(m_selectedPartId);
            p && !p->footprint_id.empty())
        {
            targetFpId = p->footprint_id;
        }
    }
    if (targetFpId.empty()) return;
    std::string resolvedFpid = m_host->ProvisionDatabaseFootprintForActiveProject(targetFpId);
    if (resolvedFpid.empty()) resolvedFpid = targetFpId;

    if (m_mode == Mode::FootprintPicker)
    {
        m_pickerResultFpid = resolvedFpid;
        EndModal(wxID_OK);
        return;
    }

    nlohmann::json listArr;
    if (!m_host->ListActiveSchematicComponentsJson(listArr) || !listArr.is_array())
    {
        setStatusMessage(Wx("封装已就绪: " + resolvedFpid));
        return;
    }
    auto& db = m_host->GetPartsDatabase();
    library::PartsDatabase::SetGlobalActiveInstance(&db);

    nlohmann::json updates = nlohmann::json::array();
    for (const auto& c : listArr)
    {
        if (c.is_object() && c.value("is_selected", false))
        {
            nlohmann::json item = {
                {"uuid", c.value("uuid", "")},
                {"ref", c.value("ref", "")},
                {"footprint", resolvedFpid},
            };

            library::PartsDatabase::SkuReconcileInput recIn;
            recIn.ref_prefix    = c.value("ref", std::string());
            if (recIn.ref_prefix.empty())
                recIn.ref_prefix = c.value("lib_id", std::string());
            recIn.new_value     = c.value("value", std::string());
            recIn.new_footprint = resolvedFpid;
            recIn.current_lcsc  = c.value("lcsc_part", std::string());
            recIn.current_mpn   = c.value("mpn", std::string());

            const auto rec = db.ReconcileComponentSkuOnParamChange(recIn);
            if (rec.action == library::PartsDatabase::SkuReconcileAction::AutoUpdatedSku)
            {
                item["lcsc_part"]    = rec.lcsc;
                item["mpn"]          = rec.mpn;
                item["manufacturer"] = rec.manufacturer;
                item["specs"]        = rec.specs;
                item["part_id"]      = rec.part_id;
                item["package_code"] = rec.package_code;
            }
            else if (rec.action == library::PartsDatabase::SkuReconcileAction::ClearStaleSku)
            {
                item["lcsc_part"]    = "";
                item["mpn"]          = "";
                item["manufacturer"] = "";
                item["specs"]        = "";
                item["part_id"]      = "";
                item["package_code"] = "";
            }
            updates.push_back(std::move(item));
        }
    }
    if (updates.empty())
    {
        setStatusMessage(Wx("请先在原理图选中器件，或点击「放到 PCB」直接放置"));
        return;
    }
    int n = 0;
    if (m_host->BatchUpdateActiveSchematicComponentsJson(updates, "套用封装 " + resolvedFpid, &n))
    {
        reloadSchematicRows();
        setStatusMessage(Wx("已为 " + std::to_string(n) + " 个器件套用封装: " + resolvedFpid));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::placeSelectedFootprintInPcb()
{
    if (!m_host || m_selectedFpId.empty()) return;
    const auto* fp = m_host->GetPartsDatabase().FindFootprint(m_selectedFpId);
    const std::string fpid = (fp && !fp->kicad_fpid.empty()) ? fp->kicad_fpid : m_selectedFpId;
    if (m_host->PlaceGlobalFootprintInPcb(fpid))
    {
        setStatusMessage(Wx("已在 PCB 发起交互放置封装: " + fpid));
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

void LIXTEEN_PARTS_DB_DIALOG::bindLocal3dModelForSelectedFootprint()
{
    if (!m_host || m_selectedFpId.empty()) return;
    wxFileDialog fd(this, Wx("选择 3D 模型文件 (.step / .stp / .wrl)"), wxEmptyString, wxEmptyString,
                    Wx("3D 模型 (*.step;*.stp;*.wrl)|*.step;*.stp;*.wrl"),
                    wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (fd.ShowModal() != wxID_OK) return;

    std::string err;
    const std::filesystem::path src(fd.GetPath().wc_str());
    if (!m_host->GetPartsDatabase().BindLocal3dModelToFootprint(
            m_selectedFpId, src, m_host->GetUserLibraryRoot(), {0, 0, 0}, {0, 0, 0}, &err))
    {
        setStatusMessage(Wx("绑定 3D 失败: " + err), true);
        return;
    }
    if (const auto* fp = m_host->GetPartsDatabase().FindFootprint(m_selectedFpId))
    {
        const std::string nick = ExtractLibNick(fp->kicad_fpid);
        if (!nick.empty()) m_host->SyncAndBroadcastLibraryMutation(nick, false, false);
    }
    rebuildFootprintList();
    rebuildPartList();
    setStatusMessage(Wx("已导入并绑定 3D 模型，同步更新高度"));
}

void LIXTEEN_PARTS_DB_DIALOG::generateParametric3dForSelectedFootprint()
{
    if (!m_host || m_selectedFpId.empty()) return;
    std::string err;
    if (!m_host->GetPartsDatabase().GenerateParametricStepForFootprint(
            m_selectedFpId, m_host->GetUserLibraryRoot(), 0.0, &err))
    {
        setStatusMessage(Wx("生成 STEP 3D 失败: " + err), true);
        return;
    }
    if (const auto* fp = m_host->GetPartsDatabase().FindFootprint(m_selectedFpId))
    {
        const std::string nick = ExtractLibNick(fp->kicad_fpid);
        if (!nick.empty()) m_host->SyncAndBroadcastLibraryMutation(nick, false, false);
    }
    rebuildFootprintList();
    rebuildPartList();
    setStatusMessage(Wx("已生成参数化 STEP 3D 模型并绑定"));
}

void LIXTEEN_PARTS_DB_DIALOG::unbind3dModelForSelectedFootprint()
{
    if (!m_host || m_selectedFpId.empty()) return;
    std::string err;
    if (!m_host->GetPartsDatabase().Unbind3dModelFromFootprint(m_selectedFpId, &err))
    {
        setStatusMessage(Wx("解绑 3D 失败: " + err), true);
        return;
    }
    if (const auto* fp = m_host->GetPartsDatabase().FindFootprint(m_selectedFpId))
    {
        const std::string nick = ExtractLibNick(fp->kicad_fpid);
        if (!nick.empty()) m_host->SyncAndBroadcastLibraryMutation(nick, false, false);
    }
    rebuildFootprintList();
    setStatusMessage(Wx("已解绑 3D 模型"));
}

void LIXTEEN_PARTS_DB_DIALOG::selectFootprintDensityVariant(const std::string& aTargetTier)
{
    if (!m_host || m_selectedFpId.empty()) return;
    const std::string curTier = library::ExtractFootprintDensityTier(m_selectedFpId);
    const std::string want    = (aTargetTier == "HD") ? "HD" : "N";
    if (curTier == want)
    {
        if (m_fpVariantSeg) m_fpVariantSeg->SetSelectedIndex(want == "HD" ? 1 : 0);
        return;
    }

    const std::string toggledId = library::ApplyFootprintDensitySuffix(m_selectedFpId, want);
    const auto*       found     = m_host->GetPartsDatabase().FindFootprint(toggledId);
    if (!found)
    {
        if (m_fpVariantSeg) m_fpVariantSeg->SetSelectedIndex(curTier == "HD" ? 1 : 0);
        setStatusMessage(Wx(std::string("当前封装暂无对应的 ") +
                            (want == "HD" ? "高密 HD" : "标准 N") + " 变体"),
                         true);
        return;
    }

    // Per-footprint independent density switch: NEVER overwrite m_fpDensity / m_fpDensitySeg!
    // Update only the right inspector preview & active placement/apply target, and sync selection
    // only if the target variant already exists inside the user's current left filter list.
    const library::FootprintRecord targetCopy = *found;
    if (m_fpListBox)
    {
        const std::string lowT = LowerAscii(targetCopy.footprint_id);
        for (std::size_t i = 0; i < m_filteredFootprints.size(); ++i)
        {
            if (LowerAscii(m_filteredFootprints[i].footprint_id) == lowT)
            {
                m_fpListBox->SetSelection(static_cast<int>(i));
                m_fpListBox->ScrollToRow(i);
                break;
            }
        }
    }
    updateFootprintInspectorForRecord(targetCopy);
    setStatusMessage(Wx("已仅将当前封装切换为 " + targetCopy.footprint_id +
                        (want == "HD" ? "（高密 HD）" : "（标准 N）")));
}

void LIXTEEN_PARTS_DB_DIALOG::switchSelectedFootprintDensityVariant()
{
    if (m_selectedFpId.empty()) return;
    const std::string curTier = library::ExtractFootprintDensityTier(m_selectedFpId);
    selectFootprintDensityVariant(curTier == "HD" ? "N" : "HD");
}

void LIXTEEN_PARTS_DB_DIALOG::toggleCustomFootprintCard(bool aCreateNew)
{
    if (!m_fpNewCard) return;
    const bool showNow = aCreateNew ? true : !m_fpNewCard->IsShown();
    if (showNow)
    {
        if (!aCreateNew && m_host && !m_selectedFpId.empty())
        {
            if (const auto* f = m_host->GetPartsDatabase().FindFootprint(m_selectedFpId))
            {
                m_editingExistingFpId = f->footprint_id;
                std::string libNick = ExtractLibNick(f->kicad_fpid);
                if (libNick.empty()) libNick = "LX_FP_User";
                if (m_newFpLibCtrl) m_newFpLibCtrl->SetValue(Wx(libNick));
                if (m_newFpCodeCtrl) m_newFpCodeCtrl->SetValue(Wx(f->footprint_id));
                if (m_newFpDispCtrl) m_newFpDispCtrl->SetValue(Wx(f->display_name));
                if (m_newFpFamilyCtrl) m_newFpFamilyCtrl->SetValue(Wx(f->package_family));
                if (m_newFpPinsCtrl) m_newFpPinsCtrl->SetValue(Wx(std::to_string(f->pin_count)));
                if (m_newFpPitchCtrl) m_newFpPitchCtrl->SetValue(Wx(FormatMm(f->pitch_mm)));
                if (m_newFpSizeCtrl) m_newFpSizeCtrl->SetValue(Wx(FormatMm(f->body_w_mm) + "x" + FormatMm(f->body_h_mm)));
            }
        }
        else
        {
            m_editingExistingFpId.clear();
            std::string defLib = "LX_FP_User";
            if (m_fpFamily == "chip") defLib = "LX_FP_Chip";
            else if (m_fpFamily == "sot_sod") defLib = "LX_FP_Discrete";
            else if (m_fpFamily == "soic_tssop" || m_fpFamily == "sop_soic") defLib = "LX_FP_IC_Dual";
            else if (m_fpFamily == "qfn_qfp" || m_fpFamily == "bga") defLib = "LX_FP_IC_Quad";
            else if (m_fpFamily == "power_ind") defLib = "LX_FP_Power_Ind";
            else if (m_fpFamily == "crystal_sw") defLib = "LX_FP_Crystal_Sw";
            else if (m_fpFamily == "connector") defLib = "LX_FP_Conn";
            if (m_newFpLibCtrl) m_newFpLibCtrl->SetValue(Wx(defLib));
            if (m_newFpCodeCtrl) m_newFpCodeCtrl->SetValue(Wx("SOIC-16_3.9x9.9_P1.27"));
            if (m_newFpDispCtrl) m_newFpDispCtrl->SetValue(Wx("SOIC-16"));
            if (m_newFpFamilyCtrl) m_newFpFamilyCtrl->SetValue(Wx(m_fpFamily.empty() ? "soic_tssop" : m_fpFamily));
            if (m_newFpPinsCtrl) m_newFpPinsCtrl->SetValue(Wx("16"));
            if (m_newFpPitchCtrl) m_newFpPitchCtrl->SetValue(Wx("1.27"));
            if (m_newFpSizeCtrl) m_newFpSizeCtrl->SetValue(Wx("3.9x9.9"));
        }
    }
    else
    {
        m_editingExistingFpId.clear();
    }
    m_fpNewCard->Show(showNow);
    if (m_fpInspCard) m_fpInspCard->Layout();
    if (m_globalFpPanel) m_globalFpPanel->Layout();
}

void LIXTEEN_PARTS_DB_DIALOG::saveCustomFootprintFromCard()
{
    if (!m_host || !m_newFpCodeCtrl || !m_newFpFamilyCtrl || !m_newFpPinsCtrl || !m_newFpPitchCtrl) return;
    library::FootprintRecord rec;
    const library::FootprintRecord* existing =
        m_editingExistingFpId.empty() ? nullptr : m_host->GetPartsDatabase().FindFootprint(m_editingExistingFpId);
    if (existing)
    {
        rec = *existing;
    }

    rec.footprint_id   = TrimAscii(SafeUtf8(m_newFpCodeCtrl->GetValue()));
    rec.standard_code  = library::NormalizeBomBasePackage(rec.footprint_id, true);
    if (rec.standard_code.empty()) rec.standard_code = rec.footprint_id;
    rec.display_name   = TrimAscii(SafeUtf8(m_newFpDispCtrl ? m_newFpDispCtrl->GetValue() : wxString()));
    if (rec.display_name.empty()) rec.display_name = rec.footprint_id;
    rec.package_family = TrimAscii(SafeUtf8(m_newFpFamilyCtrl->GetValue()));
    if (rec.package_family.empty()) rec.package_family = "soic_tssop";
    if (!existing || rec.mount_type.empty())
    {
        rec.mount_type = (rec.package_family == "connector") ? "THT" : "SMD";
    }
    const std::string rawPinsSpec = TrimAscii(SafeUtf8(m_newFpPinsCtrl->GetValue()));
    int               rectNx      = 0;
    int               rectNy      = 0;
    int               bgaRows     = 0;
    int               bgaCols     = 0;
    std::string       exclBalls;
    {
        std::string       mainTok  = rawPinsSpec;
        const std::size_t minusPos = rawPinsSpec.find('-');
        if (minusPos != std::string::npos && minusPos > 0)
        {
            mainTok   = TrimAscii(rawPinsSpec.substr(0, minusPos));
            exclBalls = TrimAscii(rawPinsSpec.substr(minusPos + 1));
        }
        const std::string lowMain = LowerAscii(mainTok);
        const std::size_t xPos    = lowMain.find('x');
        if (xPos != std::string::npos)
        {
            const int         a       = std::atoi(lowMain.substr(0, xPos).c_str());
            const int         b       = std::atoi(lowMain.substr(xPos + 1).c_str());
            const std::string lowCode = LowerAscii(rec.footprint_id + " " + rec.package_family);
            if (lowCode.find("bga") != std::string::npos && a >= 2 && b >= 2)
            {
                bgaCols = a;
                bgaRows = b;
            }
            else if (a >= 1 && b >= 1)
            {
                rectNx = a;
                rectNy = b;
            }
        }
    }
    long pins = existing ? existing->pin_count : 8;
    if (rectNx > 0 && rectNy > 0)
        pins = 2L * (rectNx + rectNy);
    else if (bgaRows >= 2 && bgaCols >= 2)
        pins = static_cast<long>(bgaRows * bgaCols);
    else
        m_newFpPinsCtrl->GetValue().ToLong(&pins);
    rec.pin_count = std::clamp(static_cast<int>(pins), 1, 1024);
    double pitch  = existing ? existing->pitch_mm : 1.27;
    m_newFpPitchCtrl->GetValue().ToDouble(&pitch);
    rec.pitch_mm = (std::max)(0.2, pitch);
    double bw = existing ? existing->body_w_mm : ((rec.pin_count > 16) ? 6.0 : 4.0);
    double bh = existing ? existing->body_h_mm : (std::max)(2.0, rec.pin_count * 0.4 * rec.pitch_mm);
    if (m_newFpSizeCtrl)
    {
        const std::string szStr = LowerAscii(TrimAscii(SafeUtf8(m_newFpSizeCtrl->GetValue())));
        const size_t xp = szStr.find('x');
        if (xp != std::string::npos)
        {
            const double wv = std::atof(szStr.substr(0, xp).c_str());
            const double hv = std::atof(szStr.substr(xp + 1).c_str());
            if (wv > 0.1 && hv > 0.1) { bw = wv; bh = hv; }
        }
    }
    rec.body_w_mm   = bw;
    rec.body_h_mm   = bh;

    std::string libNick = TrimAscii(SafeUtf8(m_newFpLibCtrl ? m_newFpLibCtrl->GetValue() : wxString()));
    if (libNick.empty())
    {
        libNick = existing ? ExtractLibNick(existing->kicad_fpid) : std::string();
    }
    if (libNick.empty()) libNick = "LX_FP_User";
    rec.kicad_fpid = libNick + ":" + StripLibPrefix(rec.footprint_id);

    if (rec.keywords.empty())
    {
        rec.keywords = LowerAscii(rec.footprint_id + " " + rec.standard_code) + " user";
    }
    if (rec.description.empty())
    {
        rec.description = "用户编辑封装";
    }
    rec.source_kind = "user";

    if ((rectNx > 0 && rectNy > 0) || !exclBalls.empty() || (bgaRows >= 2 && bgaCols >= 2))
    {
        const std::string            lowCode = LowerAscii(rec.footprint_id + " " + rec.package_family);
        library::IpcPackageArchetype arch    = library::IpcPackageArchetype::QFN_DFN;
        if (lowCode.find("bga") != std::string::npos || !exclBalls.empty() || (bgaRows >= 2 && bgaCols >= 2))
            arch = library::IpcPackageArchetype::BGA;
        else if (lowCode.find("qfp") != std::string::npos)
            arch = library::IpcPackageArchetype::QFP_LQFP;

        library::IpcFootprintParams ipcP = library::MakeDefaultIpcFootprintParams(arch);
        ipcP.custom_name                 = StripLibPrefix(rec.footprint_id);
        ipcP.description                 = rec.description;
        ipcP.pin_count                   = rec.pin_count;
        ipcP.pins_horizontal             = rectNx;
        ipcP.pins_vertical               = rectNy;
        ipcP.pitch_mm                    = rec.pitch_mm;
        ipcP.body_w_mm                   = rec.body_w_mm;
        ipcP.body_h_mm                   = rec.body_h_mm;
        if (arch == library::IpcPackageArchetype::QFN_DFN)
            ipcP.lead_span_nom_mm = rec.body_w_mm;
        else if (arch == library::IpcPackageArchetype::BGA)
        {
            if (bgaRows >= 2) ipcP.bga_rows = bgaRows;
            if (bgaCols >= 2) ipcP.bga_cols = bgaCols;
            ipcP.excluded_balls = exclBalls;
        }
        std::string           outFpid, outName, genErr;
        std::filesystem::path outMod, outStep;
        if (m_host->GenerateAndRegisterIpc7351Footprint(ipcP, false, outFpid, outName, outMod, outStep, &genErr))
        {
            m_selectedFpId = outName;
            m_editingExistingFpId.clear();
            if (m_fpNewCard) m_fpNewCard->Hide();
            if (m_globalFpPanel) m_globalFpPanel->Layout();
            rebuildFootprintDynamicFacets();
            rebuildFootprintList();
            updateActiveTabLayout();
            setStatusMessage(Wx("已按 IPC-7351 生成封装: " + outFpid));
            return;
        }
    }

    std::string err;
    if (m_host->SaveAndSyncGlobalFootprintToDisk(rec, &err))
    {
        m_selectedFpId = rec.footprint_id;
        m_editingExistingFpId.clear();
        if (m_fpNewCard) m_fpNewCard->Hide();
        if (m_globalFpPanel) m_globalFpPanel->Layout();
        rebuildFootprintDynamicFacets();
        rebuildFootprintList();
        updateActiveTabLayout();
        setStatusMessage(Wx("已保存封装: " + rec.kicad_fpid));
    }
    else
    {
        setStatusMessage(Wx("保存失败: " + err), true);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::deleteSelectedGlobalFootprint()
{
    if (!m_host || m_selectedFpId.empty()) return;
    auto& db = m_host->GetPartsDatabase();
    const auto* fp = db.FindFootprint(m_selectedFpId);
    const std::string delId = m_selectedFpId;
    const std::string libNick = fp ? ExtractLibNick(fp->kicad_fpid) : ExtractLibNick(delId);
    const int reuseCnt = db.CountPartsUsingFootprint(delId);
    const bool isBuiltin = fp && fp->source_kind == "builtin";

    std::string msg = "确认删除全局封装「" + delId + "」吗？";
    if (reuseCnt > 0)
        msg += "\n当前有 " + std::to_string(reuseCnt) + " 种器件引用该封装（器件本身保留，需后续重新绑定封装）。";
    if (isBuiltin)
        msg += "\n（这是内置标准封装，删除后重启不会复活，可随时在右上角「库路径→恢复默认内置库」中还原。）";
    if (!ShowLixteenConfirmDialog(this, m_host, "删除全局封装", msg, "确认删除", true))
        return;

    std::string err;
    if (db.DeleteGlobalFootprint(delId, &err, m_host->GetUserLibraryRoot()))
    {
        m_selectedFpId.clear();
        if (!libNick.empty()) m_host->SyncAndBroadcastLibraryMutation(libNick, false, false);
        rebuildFootprintDynamicFacets();
        rebuildFootprintList();
        updateActiveTabLayout();
        setStatusMessage(Wx("已删除全局封装: " + delId));
    }
    else
    {
        setStatusMessage(Wx("删除失败: " + err), true);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::jumpToPartsReusingFootprint(const std::string& aFpId)
{
    if (IsBeingDeleted()) return;
    const std::string fpId = aFpId;
    m_partQuery.clear();
    m_partCategory.clear();
    m_partFavOnly = false;
    m_partPackageFilter.clear();
    m_partSymbolReuseFilter.clear();
    m_partFootprintReuseFilter = fpId;
    if (m_partSearchCtrl) m_partSearchCtrl->ChangeValue(wxEmptyString);
    rebuildCategoryTree();
    SelectMainTab(1);
    rebuildDynamicCategoryFilters();
    rebuildPartList();
    setStatusMessage(Wx("已筛选复用封装「" + fpId + "」的器件"));
}

void LIXTEEN_PARTS_DB_DIALOG::createNewPartReusingFootprint(const library::FootprintRecord& aFp)
{
    SelectMainTab(1);
    m_selectedPartId.clear();
    m_partEditMode = true;
    updatePartInspectorEditMode();
    if (m_edPartIdCtrl) m_edPartIdCtrl->SetValue(Wx("USR_" + aFp.standard_code + "_NEW"));
    const std::string cat = (aFp.package_family == "chip") ? "capacitor" :
                            (aFp.package_family == "power_ind") ? "inductor" :
                            (aFp.package_family == "sot_sod") ? "discrete" :
                            (aFp.package_family == "qfn_qfp") ? "mcu_mpu" : "power_ic";
    const std::string sym = (cat == "capacitor") ? "LX_SYM_Passive:C" :
                            (cat == "inductor")  ? "LX_SYM_Passive:L" :
                            (cat == "discrete")  ? "LX_SYM_Discrete:D" : "LX_SYM_PowerIC:AMS1117-3.3";
    if (m_edPartCatCtrl) m_edPartCatCtrl->SetValue(Wx(cat + "|" + sym));
    if (m_edPartValCtrl) m_edPartValCtrl->SetValue(wxEmptyString);
    if (m_edPartHeightCtrl)
        m_edPartHeightCtrl->SetValue(aFp.body_z_mm > 0.01 ? Wx(FormatMm(aFp.body_z_mm)) : wxString());
    if (m_edPartFpCtrl) m_edPartFpCtrl->SetValue(Wx(aFp.footprint_id));
    if (m_edPartLcscCtrl) m_edPartLcscCtrl->SetValue(Wx("C"));
    if (m_edPartMpnCtrl) m_edPartMpnCtrl->SetValue(wxEmptyString);
    if (m_edPartMfrCtrl) m_edPartMfrCtrl->SetValue(wxEmptyString);
    if (m_edPartSpecsCtrl) m_edPartSpecsCtrl->SetValue(wxEmptyString);
    setStatusMessage(Wx("已绑定封装 " + aFp.footprint_id + "，请填写参数后保存"));
}

void LIXTEEN_PARTS_DB_DIALOG::cloneSelectedPartReusingFootprint()
{
    if (!m_host || m_selectedPartId.empty()) return;
    const auto* src = m_host->GetPartsDatabase().FindPart(m_selectedPartId);
    if (!src) return;
    m_selectedPartId.clear();
    m_partEditMode = true;
    updatePartInspectorEditMode();
    if (m_edPartIdCtrl) m_edPartIdCtrl->SetValue(Wx("USR_" + src->package_code + "_NEW"));
    if (m_edPartCatCtrl) m_edPartCatCtrl->SetValue(Wx(src->category + "|" + src->symbol_lib_id));
    if (m_edPartValCtrl) m_edPartValCtrl->SetValue(Wx(src->value));
    if (m_edPartHeightCtrl)
        m_edPartHeightCtrl->SetValue(src->height_mm > 0.01 ? Wx(FormatMm(src->height_mm)) : wxString());
    if (m_edPartFpCtrl) m_edPartFpCtrl->SetValue(Wx(src->footprint_id));
    if (m_edPartLcscCtrl) m_edPartLcscCtrl->SetValue(Wx("C"));
    if (m_edPartMpnCtrl) m_edPartMpnCtrl->SetValue(wxEmptyString);
    if (m_edPartMfrCtrl) m_edPartMfrCtrl->SetValue(Wx(src->manufacturer));
    if (m_edPartSpecsCtrl) m_edPartSpecsCtrl->SetValue(Wx(src->specs));
    if (m_edPartDsCtrl) m_edPartDsCtrl->SetValue(wxEmptyString);
    if (m_edPartBuyCtrl) m_edPartBuyCtrl->SetValue(wxEmptyString);
}

}  // namespace lixteen::wb
