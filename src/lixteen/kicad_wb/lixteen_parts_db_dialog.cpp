#include "kicad_wb/parts_db/parts_db_internal.h"
#include <pgm_base.h>
#include <wx/display.h>

namespace lixteen::wb
{
using namespace lixteen::wb::parts_db_detail;

// ============================================================================
// LIXTEEN_PARTS_DB_DIALOG Implementation
// ============================================================================
LIXTEEN_PARTS_DB_DIALOG::LIXTEEN_PARTS_DB_DIALOG(wxWindow*               aParent,
                                                 LIXTEEN_WORKBENCH_HOST* aHost,
                                                 Mode                    aMode,
                                                 const std::string&      aInitialTabOrFpid,
                                                 const std::string&      aSymbolNetlist)
    : wxDialog(aMode == Mode::Studio ? nullptr : aParent, wxID_ANY,
               Wx(aMode == Mode::FootprintPicker ? "选择 PCB 封装" : "库中心"),
               wxDefaultPosition, wxDefaultSize,
               (aMode == Mode::Studio
                    ? (wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxMINIMIZE_BOX | wxCLIP_CHILDREN)
                    : (wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxCLIP_CHILDREN)))
    , m_host(aHost)
    , m_mode(aMode)
    , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    , m_hintPinCount(ParseHintPinCountFromNetlist(aSymbolNetlist))
    , m_initialFpid(aMode == Mode::FootprintPicker ? aInitialTabOrFpid : std::string())
    , m_searchDebounceTimer(this)
{
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { flushPendingSearchRefresh(); }, m_searchDebounceTimer.GetId());
    SetName(wxS("LixteenCustomStyledDialog"));
    SetFont(LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY));
    SetIcons(CreateLixteenAppIconBundle());
#ifdef __WXMSW__
    if (m_mode == Mode::Studio)
    {
        if (HWND hwnd = static_cast<HWND>(GetHWND()))
        {
            LONG_PTR st = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
            st |= WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_THICKFRAME;
            ::SetWindowLongPtrW(hwnd, GWL_STYLE, st);
            LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            ex |= WS_EX_APPWINDOW;
            ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
            ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        }
    }
#endif
    if (m_host)
    {
        if (!m_host->GetPartsDatabase().IsOpen() || m_mode == Mode::FootprintPicker)
        {
            m_host->RefreshPartsDatabaseWorkspaceScan();
        }
        else
        {
            // Database is already open in memory: defer incremental disk stat() check to next
            // idle tick after first frame so Studio dialog opens instantaneously!
            auto alive = m_uiAlive;
            CallAfter([this, alive]() {
                if (!alive || !alive->IsAlive() || !m_host) return;
                m_host->RefreshPartsDatabaseWorkspaceScan();
            });
        }
    }
    if (m_mode == Mode::FootprintPicker)
    {
        m_fpCompFilter = ParseFootprintPickerContext(
            m_initialFpid, aSymbolNetlist, m_host ? &m_host->GetPartsDatabase() : nullptr);
        if (m_fpCompFilter.pin_count > 0)
        {
            m_hintPinCount = m_fpCompFilter.pin_count;
        }
        // Pre-seed Parts tab category in case the user switches to [器件库] tab inside FootprintPicker
        const std::string& ck = m_fpCompFilter.component_kind;
        if (ck == "capacitor" || ck == "resistor" || ck == "inductor" ||
            ck == "crystal_clock" || ck == "switch_relay")
        {
            m_partCategory = ck;
        }
        else if (ck == "led" || ck == "diode" || ck == "transistor")
        {
            m_partCategory = "discrete";
        }
        else if (ck == "connector")
        {
            m_partCategory = "connector_mech";
        }
    }

    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Clean Industrial Header Bar
    {
        auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);

        m_titleLbl = new wxStaticText(this, wxID_ANY,
                                      Wx(m_mode == Mode::FootprintPicker ? "选择封装" : "库中心"));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
        hdrRow->Add(m_titleLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_hintLbl = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_hintLbl->Hide();

        // Flat top tabs: Studio = [器件库 | 符号库 | 封装库 | 工程 BOM], Picker = [封装库 | 器件库]
        std::vector<MacSegmentedControl::SegmentItem> tabs;
        if (m_mode == Mode::Studio)
        {
            tabs = {
                {MacIconId::ChipIc, Wx("器件库"), Wx("按分类与参数筛选元器件，支持多厂商替代与连续放置")},
                {MacIconId::PlaceComponent, Wx("符号库"), Wx("管理全局原理图符号库，支持分区调整与直接编辑")},
                {MacIconId::PcbBoard, Wx("封装库"), Wx("管理全局 PCB 封装与 3D 模型，支持导入 STEP 与直接编辑")},
                {MacIconId::Annotate, Wx("工程 BOM"), Wx("同步原理图器件参数并导出合并后 BOM")},
            };
        }
        else
        {
            tabs = {
                {MacIconId::PcbBoard, Wx("封装库"), Wx("按贴装、密度、引脚数与间距筛选封装")},
                {MacIconId::ChipIc, Wx("器件库"), Wx("从器件库选定对应封装")},
            };
        }
        m_mainTabs = new MacSegmentedControl(this, wxID_ANY, tabs);
        m_mainTabs->SetSegmentMetricsDip(86, 30);
        m_mainTabs->SetOnChanged([this](int visIdx) { selectVisualTab(visIdx); });
        hdrRow->Add(m_mainTabs, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_dbBadge = new MacStatusBadge(this, Wx("SQLite"), MacBadgeTone::Success, true);
        hdrRow->Add(m_dbBadge, 0, wxALIGN_CENTER_VERTICAL);
        hdrRow->AddStretchSpacer(1);

        if (m_mode == Mode::Studio)
        {
            m_hdrImportMenuBtn = new MacToolbarButton(this, wxID_ANY, Wx("+ 导入 / 新建"),
                                                      MacIconId::SmartImport, MacButtonVariant::PrimaryAccent);
            m_hdrImportMenuBtn->SetHasDropdown(true);
            m_hdrImportMenuBtn->SetMinHeightDip(28);
            m_hdrImportMenuBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openImportNewMenu(); });
            hdrRow->Add(m_hdrImportMenuBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_hdrLcscBrowserBtn = new MacToolbarButton(this, wxID_ANY, Wx("立创商城"),
                                                       MacIconId::OpenFolder, MacButtonVariant::TintedAccent);
            m_hdrLcscBrowserBtn->SetMinHeightDip(28);
            m_hdrLcscBrowserBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openLcscBrowserDialog(); });
            hdrRow->Add(m_hdrLcscBrowserBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_hdrLibSettingsBtn = new MacToolbarButton(this, wxID_ANY, Wx("库路径"),
                                                       MacIconId::DesignRules, MacButtonVariant::Capsule);
            m_hdrLibSettingsBtn->SetMinHeightDip(28);
            m_hdrLibSettingsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openLibrarySettingsDialog(); });
            hdrRow->Add(m_hdrLibSettingsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_hdrDockSidebarBtn = new MacToolbarButton(this, wxID_ANY, Wx("固定侧栏"),
                                                       MacIconId::SidebarRight, MacButtonVariant::Capsule);
            m_hdrDockSidebarBtn->SetMinHeightDip(28);
            m_hdrDockSidebarBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { dockToWorkbenchSidebar(); });
            hdrRow->Add(m_hdrDockSidebarBtn, 0, wxALIGN_CENTER_VERTICAL);
        }

        root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
    }

    // 2. Pages Container
    auto* pagesHost = new wxBoxSizer(wxVERTICAL);

    // ------------------------------------------------------------------------
    // Page 0: Global Symbols (mode 0) & Global Footprints (mode 1)
    // ------------------------------------------------------------------------
    m_globalLibMode  = (m_mode == Mode::FootprintPicker) ? 1 : 0;
    m_footprintsPage = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
    {
        auto* pageRoot = new wxBoxSizer(wxVERTICAL);

        // --- Sub-Panel 0A: Global Schematic Symbol Library ---
        m_globalSymPanel = new wxPanel(m_footprintsPage, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        {
            auto* symSizer = new wxBoxSizer(wxHORIZONTAL);
            auto* symLeft  = new wxBoxSizer(wxVERTICAL);

            auto* symTopRow = new wxBoxSizer(wxHORIZONTAL);
            m_symSearchCard = new MacCardPanel(m_globalSymPanel, 8);
            auto* ssSz      = new wxBoxSizer(wxHORIZONTAL);
            auto* sLens     = new MacSearchIcon(m_symSearchCard, m_dark, 13, 1.55);
            m_symSearchIcon = sLens;
            ssSz->Add(sLens, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
            m_symSearchCtrl = new wxTextCtrl(m_symSearchCard, wxID_ANY, wxEmptyString,
                                             wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxTE_PROCESS_ENTER);
            m_symSearchCtrl->SetHint(Wx("搜索符号名 / 器件 / 库名..."));
            m_symSearchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
                m_symQuery = SafeUtf8(m_symSearchCtrl->GetValue());
                scheduleSearchRefresh(4u, false);
            });
            m_symSearchCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
                m_symQuery = SafeUtf8(m_symSearchCtrl->GetValue());
                scheduleSearchRefresh(4u, true);
            });
            ssSz->Add(m_symSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, FromDIP(6));
            m_symSearchClearBtn = new MacToolbarButton(m_symSearchCard, wxID_ANY, Wx("清空"),
                                                       MacIconId::None, MacButtonVariant::Ghost);
            m_symSearchClearBtn->SetMinHeightDip(24);
            m_symSearchClearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_symSearchCtrl) m_symSearchCtrl->ChangeValue(wxEmptyString);
                m_symQuery.clear();
                scheduleSearchRefresh(4u, true);
            });
            ssSz->Add(m_symSearchClearBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            m_symSearchCard->SetSizer(ssSz);
            symTopRow->Add(m_symSearchCard, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_symNewWizardBtn = new MacToolbarButton(m_globalSymPanel, wxID_ANY, Wx("+ 新建符号"),
                                                     MacIconId::ChipIc, MacButtonVariant::TintedAccent);
            m_symNewWizardBtn->SetMinHeightDip(28);
            m_symNewWizardBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (!m_host) return;
                LIXTEEN_SYMBOL_WIZARD_DIALOG dlg(this, m_host);
                if (dlg.ShowModal() == wxID_OK)
                {
                    m_host->GetPartsDatabase().ScanGlobalUserLibraries(m_host->GetUserLibraryRoot(), true);
                    m_host->RefreshPartsDatabaseWorkspaceScan();
                    RefreshDatabaseViews();
                    setStatusMessage(Wx("已新建符号并同步至全局库"));
                }
            });
            symTopRow->Add(m_symNewWizardBtn, 0, wxALIGN_CENTER_VERTICAL);
            symLeft->Add(symTopRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

            auto* symCatRow = new wxBoxSizer(wxHORIZONTAL);
            struct SymCatDef { const char* id; const char* lbl; };
            const SymCatDef sCats[] = {
                {"", "全部"}, {"passive", "无源"}, {"discrete", "分立"},
                {"power_ic", "电源"}, {"mcu_mpu", "处理器"}, {"analog_logic", "模拟"},
                {"connector", "接口"}, {"power_net", "电源网络"}, {"user", "自建"},
            };
            for (const auto& sc : sCats)
            {
                auto* b = new MacToolbarButton(m_globalSymPanel, wxID_ANY, Wx(sc.lbl),
                                               MacIconId::None, MacButtonVariant::Capsule);
                b->SetMinHeightDip(24);
                b->SetActive(sc.id[0] == '\0');
                std::string cid = sc.id;
                b->Bind(wxEVT_BUTTON, [this, b, cid](wxCommandEvent&) {
                    m_symCategory = cid;
                    for (auto* btn : m_symCatBtns) btn->SetActive(btn == b);
                    rebuildGlobalSymbolList();
                });
                symCatRow->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                m_symCatBtns.push_back(b);
            }
            symCatRow->AddStretchSpacer(1);
            m_symMultiUnitBtn = new MacToolbarButton(m_globalSymPanel, wxID_ANY, Wx("多分区"),
                                                     MacIconId::None, MacButtonVariant::Capsule);
            m_symMultiUnitBtn->SetMinHeightDip(24);
            m_symMultiUnitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                m_symMultiUnitOnly = !m_symMultiUnitOnly;
                m_symMultiUnitBtn->SetActive(m_symMultiUnitOnly);
                rebuildGlobalSymbolList();
            });
            symCatRow->Add(m_symMultiUnitBtn, 0, wxALIGN_CENTER_VERTICAL);
            symLeft->Add(symCatRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

            m_symListCard = new MacCardPanel(m_globalSymPanel, 10);
            auto* slSz    = new wxBoxSizer(wxVERTICAL);
            m_symListBox  = new GlobalSymbolListBox(this, m_symListCard);
            slSz->Add(m_symListBox, 1, wxEXPAND | wxALL, FromDIP(4));
            m_symListCard->SetSizer(slSz);
            symLeft->Add(m_symListCard, 1, wxEXPAND);
            symSizer->Add(symLeft, 5, wxEXPAND | wxRIGHT, FromDIP(10));

            // Right Global Symbol Inspector (scales proportionally with dialog!)
            m_symInspCard = new MacCardPanel(m_globalSymPanel, 10);
            m_symInspCard->SetMinSize(wxSize(FromDIP(380), -1));
            auto* siSz = new wxBoxSizer(wxVERTICAL);

            m_symInspPreview = new PartSymbolPreviewCanvas(m_symInspCard, 210, m_dark, false);
            siSz->Add(m_symInspPreview, 2, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

            // Unit switcher + Flexible Repartition dropdown
            m_symInspUnitBar   = new wxPanel(m_symInspCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
            m_symInspUnitSizer = new wxBoxSizer(wxHORIZONTAL);
            m_symInspUnitBar->SetSizer(m_symInspUnitSizer);
            m_symInspUnitBar->Hide();
            siSz->Add(m_symInspUnitBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));

            auto* stRow = new wxBoxSizer(wxHORIZONTAL);
            m_symInspTitle = new wxStaticText(m_symInspCard, wxID_ANY, wxEmptyString,
                                              wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
            LixteenSetWindowFontRole(m_symInspTitle, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
            stRow->Add(m_symInspTitle, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_symVerifyBadge = new MacStatusBadge(m_symInspCard, Wx("已校"), MacBadgeTone::Success, true);
            stRow->Add(m_symVerifyBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

            m_symRepartBtn = new MacToolbarButton(m_symInspCard, wxID_ANY, Wx("分区"),
                                                  MacIconId::None, MacButtonVariant::Capsule);
            m_symRepartBtn->SetHasDropdown(true);
            m_symRepartBtn->SetMinHeightDip(22);
            m_symRepartBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                promptRepartitionSymbol(m_selectedSymId, m_symRepartBtn);
            });
            stRow->Add(m_symRepartBtn, 0, wxALIGN_CENTER_VERTICAL);
            siSz->Add(stRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

            m_symInspMeta = new wxStaticText(m_symInspCard, wxID_ANY, wxEmptyString);
            LixteenSetWindowFontRole(m_symInspMeta, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
            siSz->Add(m_symInspMeta, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));

            m_symInspReuseLbl = new wxStaticText(m_symInspCard, wxID_ANY, wxEmptyString);
            LixteenSetWindowFontRole(m_symInspReuseLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
            siSz->Add(m_symInspReuseLbl, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

            auto* symReuseRow = new wxBoxSizer(wxHORIZONTAL);
            m_symViewPartsBtn = new MacToolbarButton(m_symInspCard, wxID_ANY, Wx("查看复用此符号的器件 →"),
                                                     MacIconId::ChipIc, MacButtonVariant::TintedAccent);
            m_symViewPartsBtn->SetMinHeightDip(26);
            m_symViewPartsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_selectedSymId.empty()) return;
                const std::string symId = m_selectedSymId;
                PostToUiIfAlive(m_uiAlive, this, [symId](LIXTEEN_PARTS_DB_DIALOG* self) {
                    self->jumpToPartsReusingSymbol(symId);
                });
            });
            symReuseRow->Add(m_symViewPartsBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_symReuseNewPartBtn = new MacToolbarButton(m_symInspCard, wxID_ANY, Wx("复用建新料 +"),
                                                        MacIconId::None, MacButtonVariant::Capsule);
            m_symReuseNewPartBtn->SetMinHeightDip(26);
            m_symReuseNewPartBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (!m_host || m_selectedSymId.empty()) return;
                if (const auto* s = m_host->GetPartsDatabase().FindSymbol(m_selectedSymId))
                    createNewPartReusingSymbol(*s);
            });
            symReuseRow->Add(m_symReuseNewPartBtn, 0, wxALIGN_CENTER_VERTICAL);
            siSz->Add(symReuseRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

            // Inline edit card (collapsed)
            m_symEditCard = new MacCardPanel(m_symInspCard, 8);
            auto* seGrid  = new wxFlexGridSizer(2, FromDIP(5), FromDIP(6));
            seGrid->AddGrowableCol(1, 1);
            auto addSymRow = [&](const char* lbl, wxTextCtrl*& ctrl, const char* def) {
                seGrid->Add(new wxStaticText(m_symEditCard, wxID_ANY, Wx(lbl)), 0, wxALIGN_CENTER_VERTICAL);
                ctrl = new wxTextCtrl(m_symEditCard, wxID_ANY, Wx(def));
                ctrl->SetMinSize(wxSize(-1, FromDIP(24)));
                seGrid->Add(ctrl, 1, wxEXPAND);
            };
            addSymRow("所属标准库", m_edSymLibCtrl, "LX_SYM_User");
            addSymRow("符号名", m_edSymNameCtrl, "MY_IC_8P");
            addSymRow("显示名称", m_edSymDispCtrl, "自定义芯片符号");
            addSymRow("位号前缀", m_edSymPfxCtrl, "U");
            addSymRow("引脚数", m_edSymPinsCtrl, "8");
            addSymRow("默认封装", m_edSymDefFpCtrl, "LX_FP_IC_Dual:SOIC-8_3.9x4.9_P1.27");
            addSymRow("说明", m_edSymDescCtrl, "");
            auto* seWrap = new wxBoxSizer(wxVERTICAL);
            seWrap->Add(seGrid, 0, wxEXPAND | wxALL, FromDIP(8));
            m_edSymSaveBtn = new MacToolbarButton(m_symEditCard, wxID_ANY, Wx("保存到全局符号库"),
                                                  MacIconId::Save, MacButtonVariant::PrimaryAccent);
            m_edSymSaveBtn->SetMinHeightDip(26);
            m_edSymSaveBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { saveCustomSymbolFromCard(); });
            seWrap->Add(m_edSymSaveBtn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
            m_symEditCard->SetSizer(seWrap);
            m_symEditCard->Hide();
            siSz->Add(m_symEditCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

            auto* symActRow1 = new wxBoxSizer(wxHORIZONTAL);
            m_symPlaceSchBtn = new MacToolbarButton(m_symInspCard, wxID_ANY, Wx("放置到原理图"),
                                                    MacIconId::PlaceComponent, MacButtonVariant::PrimaryAccent);
            m_symPlaceSchBtn->SetMinHeightDip(28);
            m_symPlaceSchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_host && !m_selectedSymId.empty())
                {
                    if (m_host->PlaceGlobalSymbolInSchematic(m_selectedSymId))
                        setStatusMessage(Wx("已在原理图发起放置符号: " + m_selectedSymId));
                }
            });
            symActRow1->Add(m_symPlaceSchBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

            m_symOpenNativeBtn = new MacToolbarButton(m_symInspCard, wxID_ANY, Wx("编辑符号"),
                                                      MacIconId::DesignRules, MacButtonVariant::Capsule);
            m_symOpenNativeBtn->SetMinHeightDip(28);
            m_symOpenNativeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_host && !m_selectedSymId.empty()) m_host->OpenSymbolInNativeEditor(m_selectedSymId);
            });
            symActRow1->Add(m_symOpenNativeBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

            m_symLrcBtn = new MacToolbarButton(m_symInspCard, wxID_ANY, Wx("核查"),
                                               MacIconId::None, MacButtonVariant::Capsule);
            m_symLrcBtn->SetMinHeightDip(28);
            m_symLrcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (!m_host || m_selectedSymId.empty()) return;
                if (const auto* s = m_host->GetPartsDatabase().FindSymbol(m_selectedSymId))
                {
                    openLrcVerifyDialog({}, s->symbol_id, s->default_footprint_id, s->category, s->source_kind);
                }
            });
            symActRow1->Add(m_symLrcBtn, 0, wxALIGN_CENTER_VERTICAL);
            siSz->Add(symActRow1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

            auto* symActRow2 = new wxBoxSizer(wxHORIZONTAL);
            m_symToggleEditBtn = new MacToolbarButton(m_symInspCard, wxID_ANY, Wx("新建 / 改属性"),
                                                      MacIconId::None, MacButtonVariant::Capsule);
            m_symToggleEditBtn->SetMinHeightDip(26);
            m_symToggleEditBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleCustomSymbolCard(false); });
            symActRow2->Add(m_symToggleEditBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

            m_symDeleteBtn = new MacToolbarButton(m_symInspCard, wxID_ANY, Wx("删除"),
                                                  MacIconId::None, MacButtonVariant::TintedAccent);
            m_symDeleteBtn->SetSemanticTint(MacSemanticTint::Red);
            m_symDeleteBtn->SetMinHeightDip(26);
            m_symDeleteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { deleteSelectedGlobalSymbol(); });
            symActRow2->Add(m_symDeleteBtn, 0, wxALIGN_CENTER_VERTICAL);
            siSz->Add(symActRow2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

            m_symInspCard->SetSizer(siSz);
            symSizer->Add(m_symInspCard, 4, wxEXPAND);
            m_globalSymPanel->SetSizer(symSizer);
        }
        pageRoot->Add(m_globalSymPanel, 1, wxEXPAND);

        // --- Sub-Panel 0B: Global PCB Footprint Library ---
        m_globalFpPanel = new wxPanel(m_footprintsPage, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        auto* pSizer    = new wxBoxSizer(wxHORIZONTAL);
        auto* leftCol   = new wxBoxSizer(wxVERTICAL);

        // Search + Sort row
        auto* fpTopRow = new wxBoxSizer(wxHORIZONTAL);
        m_fpSearchCard = new MacCardPanel(m_globalFpPanel, 8);
        auto* scSz     = new wxBoxSizer(wxHORIZONTAL);
        auto* lens     = new MacSearchIcon(m_fpSearchCard, m_dark, 13, 1.55);
        m_fpSearchIcon = lens;
        scSz->Add(lens, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
        m_fpSearchCtrl = new wxTextCtrl(m_fpSearchCard, wxID_ANY, wxEmptyString,
                                        wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxTE_PROCESS_ENTER);
        m_fpSearchCtrl->SetHint(Wx("搜索封装代码、间距或型号 (0402 / SOIC-8 / QFN / BGA)..."));
        m_fpSearchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            m_fpQuery = SafeUtf8(m_fpSearchCtrl->GetValue());
            scheduleSearchRefresh(1u, false);
        });
        m_fpSearchCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
            m_fpQuery = SafeUtf8(m_fpSearchCtrl->GetValue());
            scheduleSearchRefresh(1u, true);
        });
        scSz->Add(m_fpSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, FromDIP(6));
        m_fpSearchClearBtn = new MacToolbarButton(m_fpSearchCard, wxID_ANY, Wx("清空"),
                                                  MacIconId::None, MacButtonVariant::Ghost);
        m_fpSearchClearBtn->SetMinHeightDip(24);
        m_fpSearchClearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_fpSearchCtrl) m_fpSearchCtrl->ChangeValue(wxEmptyString);
            m_fpQuery.clear();
            scheduleSearchRefresh(1u, true);
        });
        scSz->Add(m_fpSearchClearBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_fpSearchCard->SetSizer(scSz);
        fpTopRow->Add(m_fpSearchCard, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_fpSortBtn = new MacToolbarButton(m_globalFpPanel, wxID_ANY, Wx("排序: 默认"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_fpSortBtn->SetHasDropdown(true);
        m_fpSortBtn->SetMinHeightDip(28);
        m_fpSortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_fpSortBtn) return;
            struct SOpt { const char* mode; const char* lbl; };
            static const SOpt kOpts[] = {
                {"", "默认"}, {"recent", "最近更新"}, {"pins_asc", "引脚升序"}, {"height_asc", "高度升序"}
            };
            std::vector<LixteenMenuEntry> items;
            for (const auto& o : kOpts)
            {
                LixteenMenuEntry e;
                e.label     = Wx(o.lbl);
                e.checkable = true;
                e.radio     = true;
                e.checked   = (m_fpSortMode == o.mode);
                std::string modeStr = o.mode;
                std::string lblStr  = o.lbl;
                e.action    = [this, modeStr, lblStr]() {
                    m_fpSortMode = modeStr;
                    if (m_fpSortBtn) m_fpSortBtn->SetLabel(Wx("排序: " + lblStr));
                    rebuildFootprintList();
                };
                items.push_back(std::move(e));
            }
            ShowLixteenPopupMenu(m_fpSortBtn, items, wxPoint(0, m_fpSortBtn->GetSize().y + 2));
        });
        fpTopRow->Add(m_fpSortBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_fpNewQuickBtn = new MacToolbarButton(m_globalFpPanel, wxID_ANY, Wx("+ 新建封装"),
                                               MacIconId::PcbBoard, MacButtonVariant::TintedAccent);
        m_fpNewQuickBtn->SetMinHeightDip(28);
        m_fpNewQuickBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleCustomFootprintCard(true); });
        fpTopRow->Add(m_fpNewQuickBtn, 0, wxALIGN_CENTER_VERTICAL);
        leftCol->Add(fpTopRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        // Filter row 1: Mount + Density + Dynamic Facet Dropdowns
        auto* fRow1 = new wxBoxSizer(wxHORIZONTAL);
        m_fpMountSeg = new MacSegmentedControl(
            m_globalFpPanel, wxID_ANY,
            {{MacIconId::None, Wx("全部"), {}}, {MacIconId::None, Wx("SMD"), {}}, {MacIconId::None, Wx("THT"), {}}});
        m_fpMountSeg->SetSegmentMetricsDip(46, 25);
        m_fpMountSeg->SetOnChanged([this](int idx) {
            m_fpMount = (idx == 1) ? "SMD" : (idx == 2 ? "THT" : "");
            rebuildFootprintList();
        });
        fRow1->Add(m_fpMountSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_fpDensitySeg = new MacSegmentedControl(
            m_globalFpPanel, wxID_ANY,
            {{MacIconId::None, Wx("标准N"), {}}, {MacIconId::None, Wx("高密HD"), {}}, {MacIconId::None, Wx("全部"), {}}});
        m_fpDensitySeg->SetSegmentMetricsDip(52, 25);
        m_fpDensitySeg->SetSelectedIndex(0);
        m_fpDensitySeg->SetOnChanged([this](int idx) {
            m_fpDensity = (idx == 1) ? "HD" : (idx == 2 ? "ALL" : "N");
            rebuildFootprintList();
        });
        fRow1->Add(m_fpDensitySeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_fpFacetRowPanel = new wxPanel(m_globalFpPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        m_fpFacetRowSizer = new wxWrapSizer(wxHORIZONTAL, wxWRAPSIZER_DEFAULT_FLAGS);
        m_fpFacetRowPanel->SetSizer(m_fpFacetRowSizer);
        fRow1->Add(m_fpFacetRowPanel, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        leftCol->Add(fRow1, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_fpListCard = new MacCardPanel(m_globalFpPanel, 10);
        auto* lcSz   = new wxBoxSizer(wxVERTICAL);
        m_fpListBox  = new FootprintListBox(this, m_fpListCard);
        lcSz->Add(m_fpListBox, 1, wxEXPAND | wxALL, FromDIP(4));
        m_fpListCard->SetSizer(lcSz);
        leftCol->Add(m_fpListCard, 1, wxEXPAND);
        pSizer->Add(leftCol, 5, wxEXPAND | wxRIGHT, FromDIP(10));

        // Right Footprint Inspector (scales proportionally with dialog!)
        m_fpInspCard = new MacCardPanel(m_globalFpPanel, 10);
        m_fpInspCard->SetMinSize(wxSize(FromDIP(380), -1));
        auto* inspSz = new wxBoxSizer(wxVERTICAL);

        m_fpPreview = new FootprintPreviewCanvas(m_fpInspCard, 210, m_dark);
        inspSz->Add(m_fpPreview, 2, wxEXPAND | wxALL, FromDIP(10));

        auto* fpTitleRow = new wxBoxSizer(wxHORIZONTAL);
        m_fpInspTitle = new wxStaticText(m_fpInspCard, wxID_ANY, wxEmptyString,
                                         wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_fpInspTitle, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
        fpTitleRow->Add(m_fpInspTitle, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_fpDensityBadge = new MacStatusBadge(m_fpInspCard, Wx("标准 N"), MacBadgeTone::Accent, false);
        fpTitleRow->Add(m_fpDensityBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        m_fpVerifyBadge = new MacStatusBadge(m_fpInspCard, Wx("已校"), MacBadgeTone::Success, true);
        fpTitleRow->Add(m_fpVerifyBadge, 0, wxALIGN_CENTER_VERTICAL);
        inspSz->Add(fpTitleRow, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

        m_fpInspMeta = new wxStaticText(m_fpInspCard, wxID_ANY, wxEmptyString);
        LixteenSetWindowFontRole(m_fpInspMeta, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        inspSz->Add(m_fpInspMeta, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));

        // 3D Model Management Strip (Import STEP/WRL, Generate 3D, Unbind 3D)
        if (m_mode == Mode::Studio)
        {
            auto* m3dRow = new wxBoxSizer(wxHORIZONTAL);
            m_fpImport3dBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("导入 3D..."),
                                                   MacIconId::OpenFolder, MacButtonVariant::Capsule);
            m_fpImport3dBtn->SetMinHeightDip(24);
            m_fpImport3dBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { bindLocal3dModelForSelectedFootprint(); });
            m3dRow->Add(m_fpImport3dBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

            m_fpGen3dBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("生成 STEP 3D"),
                                                MacIconId::DesignRules, MacButtonVariant::Capsule);
            m_fpGen3dBtn->SetMinHeightDip(24);
            m_fpGen3dBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { generateParametric3dForSelectedFootprint(); });
            m3dRow->Add(m_fpGen3dBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

            m_fpUnbind3dBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("解绑 3D"),
                                                   MacIconId::None, MacButtonVariant::Ghost);
            m_fpUnbind3dBtn->SetMinHeightDip(24);
            m_fpUnbind3dBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { unbind3dModelForSelectedFootprint(); });
            m3dRow->Add(m_fpUnbind3dBtn, 0, wxALIGN_CENTER_VERTICAL);
            inspSz->Add(m3dRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
        }

        m_fpInspPartsLbl = new wxStaticText(m_fpInspCard, wxID_ANY, wxEmptyString);
        LixteenSetWindowFontRole(m_fpInspPartsLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        inspSz->Add(m_fpInspPartsLbl, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        if (m_mode == Mode::Studio)
        {
            auto* fpReuseRow = new wxBoxSizer(wxHORIZONTAL);
            m_fpViewPartsBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("查看复用此封装的器件 →"),
                                                    MacIconId::ChipIc, MacButtonVariant::TintedAccent);
            m_fpViewPartsBtn->SetMinHeightDip(26);
            m_fpViewPartsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_selectedFpId.empty()) return;
                const std::string fpId = m_selectedFpId;
                PostToUiIfAlive(m_uiAlive, this, [fpId](LIXTEEN_PARTS_DB_DIALOG* self) {
                    self->jumpToPartsReusingFootprint(fpId);
                });
            });
            fpReuseRow->Add(m_fpViewPartsBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_fpReuseNewPartBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("复用建新料 +"),
                                                       MacIconId::None, MacButtonVariant::Capsule);
            m_fpReuseNewPartBtn->SetMinHeightDip(26);
            m_fpReuseNewPartBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (!m_host || m_selectedFpId.empty()) return;
                if (const auto* f = m_host->GetPartsDatabase().FindFootprint(m_selectedFpId))
                    createNewPartReusingFootprint(*f);
            });
            fpReuseRow->Add(m_fpReuseNewPartBtn, 0, wxALIGN_CENTER_VERTICAL);
            inspSz->Add(fpReuseRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
        }

        // Inline New/Edit Footprint Card
        m_fpNewCard = new MacCardPanel(m_fpInspCard, 8);
        auto* ncSz  = new wxFlexGridSizer(2, FromDIP(5), FromDIP(6));
        ncSz->AddGrowableCol(1, 1);
        auto addFpRow = [&](const char* lbl, wxTextCtrl*& ctrl, const char* def) {
            ncSz->Add(new wxStaticText(m_fpNewCard, wxID_ANY, Wx(lbl)), 0, wxALIGN_CENTER_VERTICAL);
            ctrl = new wxTextCtrl(m_fpNewCard, wxID_ANY, Wx(def));
            ctrl->SetMinSize(wxSize(-1, FromDIP(24)));
            ncSz->Add(ctrl, 1, wxEXPAND);
        };
        addFpRow("所属标准库", m_newFpLibCtrl, "LX_FP_User");
        addFpRow("封装 ID", m_newFpCodeCtrl, "SOIC-16");
        addFpRow("显示名称", m_newFpDispCtrl, "SOIC-16");
        addFpRow("大类", m_newFpFamilyCtrl, "soic_tssop");
        addFpRow("引脚数", m_newFpPinsCtrl, "16");
        addFpRow("间距(mm)", m_newFpPitchCtrl, "1.27");
        addFpRow("本体(WxH)", m_newFpSizeCtrl, "3.9x9.9");
        auto* nWrap = new wxBoxSizer(wxVERTICAL);
        nWrap->Add(ncSz, 0, wxEXPAND | wxALL, FromDIP(8));
        m_newFpSaveBtn = new MacToolbarButton(m_fpNewCard, wxID_ANY, Wx("保存到全局封装库"),
                                              MacIconId::Save, MacButtonVariant::PrimaryAccent);
        m_newFpSaveBtn->SetMinHeightDip(26);
        m_newFpSaveBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { saveCustomFootprintFromCard(); });
        nWrap->Add(m_newFpSaveBtn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
        m_fpNewCard->SetSizer(nWrap);
        m_fpNewCard->Hide();
        inspSz->Add(m_fpNewCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

        auto* fpActRow1 = new wxBoxSizer(wxHORIZONTAL);
        if (m_mode == Mode::FootprintPicker)
        {
            m_fpApplyBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("选用此封装"),
                                                MacIconId::PcbBoard, MacButtonVariant::PrimaryAccent);
            m_fpApplyBtn->SetMinHeightDip(28);
            m_fpApplyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { applySelectedFootprintOrPick(); });
            fpActRow1->Add(m_fpApplyBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        }
        else
        {
            m_fpPlacePcbBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("放到 PCB"),
                                                   MacIconId::PcbBoard, MacButtonVariant::PrimaryAccent);
            m_fpPlacePcbBtn->SetMinHeightDip(28);
            m_fpPlacePcbBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { placeSelectedFootprintInPcb(); });
            fpActRow1->Add(m_fpPlacePcbBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

            m_fpApplyBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("套用选中"),
                                                MacIconId::SyncEco, MacButtonVariant::Capsule);
            m_fpApplyBtn->SetMinHeightDip(28);
            m_fpApplyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { applySelectedFootprintOrPick(); });
            fpActRow1->Add(m_fpApplyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        }

        m_fpOpenNativeBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("编辑封装"),
                                                 MacIconId::DesignRules, MacButtonVariant::Capsule);
        m_fpOpenNativeBtn->SetMinHeightDip(28);
        m_fpOpenNativeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_host && !m_selectedFpId.empty()) m_host->OpenFootprintInNativeEditor(m_selectedFpId);
        });
        fpActRow1->Add(m_fpOpenNativeBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        m_fpLrcBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("核查"),
                                          MacIconId::None, MacButtonVariant::Capsule);
        m_fpLrcBtn->SetMinHeightDip(28);
        m_fpLrcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host || m_selectedFpId.empty()) return;
            if (const auto* f = m_host->GetPartsDatabase().FindFootprint(m_selectedFpId))
            {
                openLrcVerifyDialog({}, {}, f->footprint_id, f->package_family, f->source_kind);
            }
        });
        fpActRow1->Add(m_fpLrcBtn, 0, wxALIGN_CENTER_VERTICAL);
        inspSz->Add(fpActRow1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

        auto* fpActRow2 = new wxBoxSizer(wxHORIZONTAL);
        m_fpVariantSeg = new MacSegmentedControl(
            m_fpInspCard, wxID_ANY,
            {{MacIconId::None, Wx("标准 N"), Wx("仅将当前选中封装切换为标准 N 密度（不影响左侧全局筛选）")},
             {MacIconId::None, Wx("高密 HD"), Wx("仅将当前选中封装切换为高密 _HD 密度（不影响左侧全局筛选）")}});
        m_fpVariantSeg->SetSegmentMetricsDip(58, 26);
        m_fpVariantSeg->SetAccentHighlight(true);
        m_fpVariantSeg->SetOnChanged([this](int idx) {
            selectFootprintDensityVariant(idx == 1 ? "HD" : "N");
        });
        fpActRow2->Add(m_fpVariantSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_fpIpcWizardBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("IPC 向导"),
                                                MacIconId::DesignRules, MacButtonVariant::Capsule);
        m_fpIpcWizardBtn->SetMinHeightDip(26);
        m_fpIpcWizardBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host) return;
            LIXTEEN_FOOTPRINT_WIZARD_DIALOG dlg(this, m_host);
            if (dlg.ShowModal() == wxID_OK && !dlg.GetCreatedFootprintId().empty())
            {
                m_selectedFpId = dlg.GetCreatedFootprintId();
                rebuildFootprintDynamicFacets();
                rebuildFootprintList();
                setStatusMessage(Wx("已生成封装: " + m_selectedFpId));
            }
        });
        fpActRow2->Add(m_fpIpcWizardBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        m_fpToggleNewBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("修改"),
                                                MacIconId::None, MacButtonVariant::Capsule);
        m_fpToggleNewBtn->SetMinHeightDip(26);
        m_fpToggleNewBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleCustomFootprintCard(false); });
        fpActRow2->Add(m_fpToggleNewBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_fpDeleteBtn = new MacToolbarButton(m_fpInspCard, wxID_ANY, Wx("删除"),
                                             MacIconId::None, MacButtonVariant::TintedAccent);
        m_fpDeleteBtn->SetSemanticTint(MacSemanticTint::Red);
        m_fpDeleteBtn->SetMinHeightDip(26);
        m_fpDeleteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { deleteSelectedGlobalFootprint(); });
        fpActRow2->Add(m_fpDeleteBtn, 0, wxALIGN_CENTER_VERTICAL);
        inspSz->Add(fpActRow2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        m_fpInspCard->SetSizer(inspSz);
        pSizer->Add(m_fpInspCard, 4, wxEXPAND);
        m_globalFpPanel->SetSizer(pSizer);
        pageRoot->Add(m_globalFpPanel, 1, wxEXPAND);

        m_footprintsPage->SetSizer(pageRoot);
    }
    pagesHost->Add(m_footprintsPage, 1, wxEXPAND);

    // ------------------------------------------------------------------------
    // Page 1: Parts Library — AD-Grade 3-Column Layout
    // ------------------------------------------------------------------------
    m_partsPage = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
    {
        auto* pSizer = new wxBoxSizer(wxHORIZONTAL);

        // Column 1 (Left ~196 DIP): Collapsible 2-Level Category Tree
        m_catTreeCard = new MacCardPanel(m_partsPage, 10);
        m_catTreeCard->SetMinSize(wxSize(FromDIP(196), -1));
        m_catTreeCard->SetMaxSize(wxSize(FromDIP(220), -1));
        {
            auto* ctSz = new wxBoxSizer(wxVERTICAL);
            auto* ctHdr = new wxBoxSizer(wxHORIZONTAL);
            auto* ctLbl = new wxStaticText(m_catTreeCard, wxID_ANY, Wx("器件分类"));
            wxFont ctf = ctLbl->GetFont();
            ctf.SetWeight(wxFONTWEIGHT_BOLD);
            ctLbl->SetFont(ctf);
            ctHdr->Add(ctLbl, 1, wxALIGN_CENTER_VERTICAL);

            m_catHideEmptyBtn = new MacToolbarButton(m_catTreeCard, wxID_ANY, Wx("非空"),
                                                     MacIconId::None, MacButtonVariant::Ghost);
            m_catHideEmptyBtn->SetMinHeightDip(20);
            m_catHideEmptyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                m_catHideEmpty = !m_catHideEmpty;
                m_catHideEmptyBtn->SetActive(m_catHideEmpty);
                rebuildCategoryTree();
            });
            ctHdr->Add(m_catHideEmptyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

            m_catAddBtn = new MacToolbarButton(m_catTreeCard, wxID_ANY, Wx("+"),
                                               MacIconId::None, MacButtonVariant::Capsule);
            m_catAddBtn->SetMinHeightDip(20);
            m_catAddBtn->SetToolTip(Wx("新建自定义分类或子类"));
            m_catAddBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                openCreateOrEditCategoryDialog({}, m_partCategory);
            });
            ctHdr->Add(m_catAddBtn, 0, wxALIGN_CENTER_VERTICAL);
            ctSz->Add(ctHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(8));

            m_catTreeBox = new CategoryTreeListBox(this, m_catTreeCard);
            ctSz->Add(m_catTreeBox, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(4));
            m_catTreeCard->SetSizer(ctSz);
        }
        pSizer->Add(m_catTreeCard, 0, wxEXPAND | wxRIGHT, FromDIP(10));

        // Column 2 (Middle Flex): Search + Sort + Dynamic Data-Driven Facets + Clean List
        auto* midCol = new wxBoxSizer(wxVERTICAL);

        auto* searchRow  = new wxBoxSizer(wxHORIZONTAL);
        m_partSearchCard = new MacCardPanel(m_partsPage, 8);
        auto* scSz       = new wxBoxSizer(wxHORIZONTAL);
        auto* lens       = new MacSearchIcon(m_partSearchCard, m_dark, 13, 1.55);
        m_partSearchIcon = lens;
        scSz->Add(lens, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
        m_partSearchCtrl = new wxTextCtrl(m_partSearchCard, wxID_ANY, wxEmptyString,
                                          wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxTE_PROCESS_ENTER);
        m_partSearchCtrl->SetHint(Wx("搜型号 / 参数 (0.1uF=100nF, 4k7=4.7k) / 封装 / LCSC..."));
        m_partSearchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            m_partQuery = SafeUtf8(m_partSearchCtrl->GetValue());
            scheduleSearchRefresh(2u, false);
        });
        m_partSearchCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
            m_partQuery = SafeUtf8(m_partSearchCtrl->GetValue());
            scheduleSearchRefresh(2u, true);
        });
        scSz->Add(m_partSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, FromDIP(6));
        m_partSearchClearBtn = new MacToolbarButton(m_partSearchCard, wxID_ANY, Wx("清空"),
                                                    MacIconId::None, MacButtonVariant::Ghost);
        m_partSearchClearBtn->SetMinHeightDip(24);
        m_partSearchClearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_partSearchCtrl) m_partSearchCtrl->ChangeValue(wxEmptyString);
            m_partQuery.clear();
            scheduleSearchRefresh(2u, true);
        });
        scSz->Add(m_partSearchClearBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_partSearchCard->SetSizer(scSz);
        searchRow->Add(m_partSearchCard, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_partSortBtn = new MacToolbarButton(m_partsPage, wxID_ANY, Wx("排序: 默认"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        m_partSortBtn->SetHasDropdown(true);
        m_partSortBtn->SetMinHeightDip(28);
        m_partSortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_partSortBtn) return;
            struct SOpt { const char* mode; const char* lbl; };
            static const SOpt kOpts[] = {
                {"", "默认"}, {"recent", "最近入库"}, {"value_asc", "参数升序"},
                {"height_asc", "高度升序"}, {"stock_desc", "库存降序"}
            };
            std::vector<LixteenMenuEntry> items;
            for (const auto& o : kOpts)
            {
                LixteenMenuEntry e;
                e.label     = Wx(o.lbl);
                e.checkable = true;
                e.radio     = true;
                e.checked   = (m_partSortMode == o.mode);
                std::string modeStr = o.mode;
                std::string lblStr  = o.lbl;
                e.action    = [this, modeStr, lblStr]() {
                    m_partSortMode = modeStr;
                    if (m_partSortBtn) m_partSortBtn->SetLabel(Wx("排序: " + lblStr));
                    rebuildPartList();
                };
                items.push_back(std::move(e));
            }
            ShowLixteenPopupMenu(m_partSortBtn, items, wxPoint(0, m_partSortBtn->GetSize().y + 2));
        });
        searchRow->Add(m_partSortBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_partNewQuickBtn = new MacToolbarButton(m_partsPage, wxID_ANY, Wx("+ 新建器件"),
                                                 MacIconId::PlaceComponent, MacButtonVariant::Capsule);
        m_partNewQuickBtn->SetMinHeightDip(28);
        m_partNewQuickBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_selectedPartId.clear();
            m_partEditMode = true;
            updatePartInspectorEditMode();
            std::string activeCat = m_partCategory;
            if (activeCat.empty() || activeCat == "__fav__") activeCat = "custom";
            const std::size_t sl = activeCat.find('/');
            if (sl != std::string::npos) activeCat = activeCat.substr(0, sl);
            std::string defSym = "LX_SYM_User:IC";
            if (activeCat == "resistor") defSym = "LX_SYM_Passive:R";
            else if (activeCat == "capacitor") defSym = "LX_SYM_Passive:C";
            else if (activeCat == "inductor") defSym = "LX_SYM_Passive:L";
            else if (activeCat == "discrete") defSym = "LX_SYM_Discrete:D";
            else if (activeCat == "power_ic") defSym = "LX_SYM_PowerIC:AMS1117-3.3";
            else if (activeCat == "mcu_mpu") defSym = "LX_SYM_MCU_MPU:STM32F103C8T6_LQFP48";
            else if (activeCat == "analog_logic") defSym = "LX_SYM_Analog_Logic:LM358";
            else if (activeCat == "crystal_clock" || activeCat == "crystal") defSym = "LX_SYM_Conn_Mech:Crystal";
            else if (activeCat == "switch_relay") defSym = "LX_SYM_Conn_Mech:SW_Push";
            else if (activeCat == "connector_mech" || activeCat == "connector") defSym = "LX_SYM_Conn_Mech:Conn_01x04";
            if (m_edPartIdCtrl) m_edPartIdCtrl->SetValue(Wx("USR_PART_NEW"));
            if (m_edPartCatCtrl) m_edPartCatCtrl->SetValue(Wx(activeCat + " | " + defSym));
            if (m_edPartValCtrl) m_edPartValCtrl->SetValue(wxEmptyString);
            if (m_edPartFpCtrl) m_edPartFpCtrl->SetValue(wxEmptyString);
            if (m_edPartHeightCtrl) m_edPartHeightCtrl->SetValue(wxEmptyString);
            if (m_edPartLcscCtrl) m_edPartLcscCtrl->SetValue(wxEmptyString);
            if (m_edPartMpnCtrl) m_edPartMpnCtrl->SetValue(wxEmptyString);
            if (m_edPartMfrCtrl) m_edPartMfrCtrl->SetValue(wxEmptyString);
            if (m_edPartSpecsCtrl) m_edPartSpecsCtrl->SetValue(wxEmptyString);
            if (m_edPartDsCtrl) m_edPartDsCtrl->SetValue(wxEmptyString);
            if (m_edPartBuyCtrl) m_edPartBuyCtrl->SetValue(wxEmptyString);
            setStatusMessage(Wx("新建器件：请填写右侧参数并点击保存"));
        });
        searchRow->Add(m_partNewQuickBtn, 0, wxALIGN_CENTER_VERTICAL);
        midCol->Add(searchRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        // Dynamic Data-Driven Parametric Facet Strip (auto-wrapping so zero buttons clip off-screen!)
        m_paramFilterCard = new MacCardPanel(m_partsPage, 8);
        auto* pfSz        = new wxBoxSizer(wxVERTICAL);
        m_dynFilterPanel  = new wxPanel(m_paramFilterCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        m_dynFilterSizer  = new wxWrapSizer(wxHORIZONTAL, wxWRAPSIZER_DEFAULT_FLAGS);
        m_dynFilterPanel->SetSizer(m_dynFilterSizer);
        pfSz->Add(m_dynFilterPanel, 0, wxEXPAND | wxALL, FromDIP(6));
        m_paramFilterCard->SetSizer(pfSz);
        midCol->Add(m_paramFilterCard, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_partListCard = new MacCardPanel(m_partsPage, 10);
        auto* plcSz    = new wxBoxSizer(wxVERTICAL);
        m_partListBox  = new PartsListBox(this, m_partListCard);
        plcSz->Add(m_partListBox, 1, wxEXPAND | wxALL, FromDIP(4));
        m_partListCard->SetSizer(plcSz);
        midCol->Add(m_partListCard, 1, wxEXPAND);
        pSizer->Add(midCol, 5, wxEXPAND | wxRIGHT, FromDIP(10));

        // Column 3 (Right Flex): Proportional Single-Page Inspector (Dual Interactive Previews + Specs + AVL + Actions)
        m_partInspCard = new MacCardPanel(m_partsPage, 10);
        m_partInspCard->SetMinSize(wxSize(FromDIP(420), -1));
        auto* pInspSz = new wxBoxSizer(wxVERTICAL);

        auto* dualPrevRow = new wxBoxSizer(wxHORIZONTAL);
        m_partSymPreview  = new PartSymbolPreviewCanvas(m_partInspCard, 160, m_dark, true);
        m_partPreview     = new FootprintPreviewCanvas(m_partInspCard, 160, m_dark, true);
        dualPrevRow->Add(m_partSymPreview, 1, wxEXPAND | wxRIGHT, FromDIP(6));
        dualPrevRow->Add(m_partPreview, 1, wxEXPAND);
        pInspSz->Add(dualPrevRow, 2, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        // Symbol unit bar + Repartition dropdown
        m_partSymUnitBar   = new wxPanel(m_partInspCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        m_partSymUnitSizer = new wxBoxSizer(wxHORIZONTAL);
        m_partSymUnitBar->SetSizer(m_partSymUnitSizer);
        m_partSymUnitBar->Hide();
        pInspSz->Add(m_partSymUnitBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));

        // Title + Verify Badge + LRC Button + Edit Toggle
        auto* nameRow   = new wxBoxSizer(wxHORIZONTAL);
        m_partInspTitle = new wxStaticText(m_partInspCard, wxID_ANY, wxEmptyString,
                                           wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_partInspTitle, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
        nameRow->Add(m_partInspTitle, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_partVerifyBadge = new MacStatusBadge(m_partInspCard, Wx("已校"), MacBadgeTone::Success, true);
        nameRow->Add(m_partVerifyBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partLrcBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("核查"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_partLrcBtn->SetMinHeightDip(22);
        m_partLrcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host || m_selectedPartId.empty()) return;
            if (const auto* p = m_host->GetPartsDatabase().FindPart(m_selectedPartId))
            {
                openLrcVerifyDialog(p->part_id, p->symbol_lib_id, p->footprint_id, p->category, p->sync_source);
            }
        });
        nameRow->Add(m_partLrcBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partRepartBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("分区"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        m_partRepartBtn->SetHasDropdown(true);
        m_partRepartBtn->SetMinHeightDip(22);
        m_partRepartBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host || m_selectedPartId.empty()) return;
            if (const auto* p = m_host->GetPartsDatabase().FindPart(m_selectedPartId))
                promptRepartitionSymbol(p->symbol_lib_id, m_partRepartBtn);
        });
        nameRow->Add(m_partRepartBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partReclassBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("归类"),
                                                MacIconId::None, MacButtonVariant::Capsule);
        m_partReclassBtn->SetHasDropdown(true);
        m_partReclassBtn->SetMinHeightDip(22);
        m_partReclassBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_selectedPartId.empty() && m_partReclassBtn)
                openReclassifyMenuForPart(m_selectedPartId, m_partReclassBtn,
                                          wxPoint(0, m_partReclassBtn->GetSize().y + 2));
        });
        nameRow->Add(m_partReclassBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partEditToggleBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("编辑"),
                                                   MacIconId::DesignRules, MacButtonVariant::Capsule);
        m_partEditToggleBtn->SetMinHeightDip(22);
        m_partEditToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_partEditMode = !m_partEditMode;
            updatePartInspectorEditMode();
        });
        nameRow->Add(m_partEditToggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partDeleteBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("删除"),
                                               MacIconId::None, MacButtonVariant::TintedAccent);
        m_partDeleteBtn->SetSemanticTint(MacSemanticTint::Red);
        m_partDeleteBtn->SetMinHeightDip(22);
        m_partDeleteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { deleteSelectedPart(); });
        nameRow->Add(m_partDeleteBtn, 0, wxALIGN_CENTER_VERTICAL);
        pInspSz->Add(nameRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        // Commercial strip: Stock / Price / Refresh / Datasheet PDF / Buy URL
        auto* mktRow    = new wxBoxSizer(wxHORIZONTAL);
        m_partMarketLbl = new wxStaticText(m_partInspCard, wxID_ANY, Wx("库存: -  |  单价: -"),
                                           wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_partMarketLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        mktRow->Add(m_partMarketLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partRefreshQuoteBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("刷新"),
                                                     MacIconId::Refresh, MacButtonVariant::Ghost);
        m_partRefreshQuoteBtn->SetMinHeightDip(22);
        m_partRefreshQuoteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { refreshMarketQuoteForSelectedPart(); });
        mktRow->Add(m_partRefreshQuoteBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

        m_partOpenDsBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("规格书"),
                                               MacIconId::DocumentSheet, MacButtonVariant::Ghost);
        m_partOpenDsBtn->SetMinHeightDip(22);
        m_partOpenDsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host || m_selectedPartId.empty()) return;
            if (const auto* p = m_host->GetPartsDatabase().FindPart(m_selectedPartId))
                openPdfViewerForPart(*p);
        });
        mktRow->Add(m_partOpenDsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

        m_partOpenBuyBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("采购页"),
                                                MacIconId::OpenFolder, MacButtonVariant::Ghost);
        m_partOpenBuyBtn->SetMinHeightDip(22);
        m_partOpenBuyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host || m_selectedPartId.empty()) return;
            const auto* p = m_host->GetPartsDatabase().FindPart(m_selectedPartId);
            if (!p) return;
            std::string target = TrimAscii(p->purchase_url);
            // Never open dead/mismatched legacy item.szlcsc.com/*.html URLs!
            if (target.find("item.szlcsc.com") != std::string::npos) target.clear();
            if (target.empty() && !p->lcsc_part.empty())
                target = "https://so.szlcsc.com/global.html?k=" + p->lcsc_part;
            if (target.empty() && !p->mpn.empty())
                target = p->mpn;
            if (!target.empty())
            {
                // Always open inside embedded Edge WebView2 (with persistent login/password autofill!)
                openLcscBrowserDialog(target);
            }
            else
            {
                setStatusMessage(Wx("当前器件暂无采购链接或立创编号"), true);
            }
        });
        mktRow->Add(m_partOpenBuyBtn, 0, wxALIGN_CENTER_VERTICAL);
        pInspSz->Add(mktRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(4));

        // Structured Specs Card (scales proportionally alongside previews!)
        m_partSpecPanel = new StructuredSpecPanel(m_partInspCard, m_dark, false);
        m_partSpecPanel->SetMinSize(wxSize(-1, FromDIP(180)));
        pInspSz->Add(m_partSpecPanel, 3, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        // Multi-Vendor AVL Alternates Compact Card
        m_partAvlCard = new MacCardPanel(m_partInspCard, 8);
        {
            auto* avlWrap = new wxBoxSizer(wxVERTICAL);
            auto* avlHdr  = new wxBoxSizer(wxHORIZONTAL);
            m_partAvlTitle = new wxStaticText(m_partAvlCard, wxID_ANY, Wx("替代厂商 (0)"));
            LixteenSetWindowFontRole(m_partAvlTitle, LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD);
            avlHdr->Add(m_partAvlTitle, 1, wxALIGN_CENTER_VERTICAL);

            m_partAddAltBtn = new MacToolbarButton(m_partAvlCard, wxID_ANY, Wx("+ 添加替代"),
                                                   MacIconId::None, MacButtonVariant::Ghost);
            m_partAddAltBtn->SetMinHeightDip(20);
            m_partAddAltBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (m_selectedPartId.empty() || !m_partAddAltBtn) return;
                std::vector<LixteenMenuEntry> items;
                LixteenMenuEntry e1;
                e1.label  = Wx("从立创商城选取添加...");
                e1.icon   = MacIconId::SmartImport;
                e1.action = [this]() {
                    std::string q;
                    if (m_host)
                    {
                        if (const auto* p = m_host->GetPartsDatabase().FindPart(m_selectedPartId))
                            q = p->value + " " + p->package_code;
                    }
                    openLcscBrowserDialog(q, m_selectedPartId);
                };
                items.push_back(std::move(e1));

                LixteenMenuEntry e2;
                e2.label  = Wx("手动录入替代厂商...");
                e2.action = [this]() { openAddManualAlternateDialog(m_selectedPartId); };
                items.push_back(std::move(e2));

                ShowLixteenPopupMenu(m_partAddAltBtn, items, wxPoint(0, m_partAddAltBtn->GetSize().y + 2));
            });
            avlHdr->Add(m_partAddAltBtn, 0, wxALIGN_CENTER_VERTICAL);
            avlWrap->Add(avlHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

            m_partAvlListPanel = new wxPanel(m_partAvlCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
            m_partAvlListSizer = new wxBoxSizer(wxVERTICAL);
            m_partAvlListPanel->SetSizer(m_partAvlListSizer);
            avlWrap->Add(m_partAvlListPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
            m_partAvlCard->SetSizer(avlWrap);
        }
        pInspSz->Add(m_partAvlCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        // Inline Parameter Editor Panel (hidden by default)
        m_partEditPanel = new wxPanel(m_partInspCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        auto* editWrap  = new wxBoxSizer(wxVERTICAL);
        auto* edGrid    = new wxFlexGridSizer(2, FromDIP(4), FromDIP(6));
        edGrid->AddGrowableCol(1, 1);
        auto addField = [&](const char* label, wxTextCtrl*& ctrl) {
            edGrid->Add(new wxStaticText(m_partEditPanel, wxID_ANY, Wx(label)), 0, wxALIGN_CENTER_VERTICAL);
            ctrl = new wxTextCtrl(m_partEditPanel, wxID_ANY);
            edGrid->Add(ctrl, 1, wxEXPAND);
        };
        auto addPairedField = [&](const char* label1, wxTextCtrl*& ctrl1,
                                  const char* label2, wxTextCtrl*& ctrl2, int rightWidthDip) {
            edGrid->Add(new wxStaticText(m_partEditPanel, wxID_ANY, Wx(label1)), 0, wxALIGN_CENTER_VERTICAL);
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            ctrl1 = new wxTextCtrl(m_partEditPanel, wxID_ANY);
            row->Add(ctrl1, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            row->Add(new wxStaticText(m_partEditPanel, wxID_ANY, Wx(label2)), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            ctrl2 = new wxTextCtrl(m_partEditPanel, wxID_ANY);
            ctrl2->SetMinSize(wxSize(FromDIP(rightWidthDip), -1));
            row->Add(ctrl2, 0, wxALIGN_CENTER_VERTICAL);
            edGrid->Add(row, 1, wxEXPAND);
        };
        addPairedField("物料 ID", m_edPartIdCtrl, "LCSC", m_edPartLcscCtrl, 86);
        addField("分类|符号", m_edPartCatCtrl);
        addPairedField("参数 Value", m_edPartValCtrl, "高度mm", m_edPartHeightCtrl, 64);

        edGrid->Add(new wxStaticText(m_partEditPanel, wxID_ANY, Wx("绑定封装")), 0, wxALIGN_CENTER_VERTICAL);
        auto* fpPickRow = new wxBoxSizer(wxHORIZONTAL);
        m_edPartFpCtrl  = new wxTextCtrl(m_partEditPanel, wxID_ANY);
        fpPickRow->Add(m_edPartFpCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_edPartPickFpBtn = new MacToolbarButton(m_partEditPanel, wxID_ANY, Wx("选封装"),
                                                 MacIconId::PcbBoard, MacButtonVariant::Capsule);
        m_edPartPickFpBtn->SetMinHeightDip(24);
        m_edPartPickFpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            SelectGlobalLibSubMode(1);
            SelectMainTab(0);
        });
        fpPickRow->Add(m_edPartPickFpBtn, 0, wxALIGN_CENTER_VERTICAL);
        edGrid->Add(fpPickRow, 1, wxEXPAND);

        addPairedField("型号 MPN", m_edPartMpnCtrl, "厂商", m_edPartMfrCtrl, 86);
        addField("规格参数", m_edPartSpecsCtrl);
        addField("规格书 URL", m_edPartDsCtrl);
        addField("采购链接", m_edPartBuyCtrl);
        editWrap->Add(edGrid, 0, wxEXPAND);

        m_partSaveBtn = new MacToolbarButton(m_partEditPanel, wxID_ANY, Wx("保存到数据库"),
                                             MacIconId::Save, MacButtonVariant::TintedAccent);
        m_partSaveBtn->SetMinHeightDip(26);
        m_partSaveBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { saveCustomPartFromEditor(); });
        editWrap->Add(m_partSaveBtn, 0, wxEXPAND | wxTOP, FromDIP(6));
        m_partEditPanel->SetSizer(editWrap);
        m_partEditPanel->Hide();
        pInspSz->Add(m_partEditPanel, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        // Bottom Dual-Canvas Action Bar
        auto* r2Btns = new wxBoxSizer(wxHORIZONTAL);
        m_partFavBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("☆ 收藏"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_partFavBtn->SetMinHeightDip(28);
        m_partFavBtn->SetToolTip(Wx("加入或移出我的收藏"));
        m_partFavBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleFavoriteSelectedPart(); });
        r2Btns->Add(m_partFavBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partApplyBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("套用"),
                                              MacIconId::SyncEco, MacButtonVariant::Capsule);
        m_partApplyBtn->SetMinHeightDip(28);
        m_partApplyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { applySelectedPartToSchematicSelection(); });
        r2Btns->Add(m_partApplyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partPlacePcbBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("放 PCB"),
                                                 MacIconId::PcbBoard, MacButtonVariant::Capsule);
        m_partPlacePcbBtn->SetMinHeightDip(28);
        m_partPlacePcbBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { placeSelectedPartOnPcbCanvas(); });
        r2Btns->Add(m_partPlacePcbBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_partPlaceBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("放置到原理图"),
                                              MacIconId::PlaceComponent, MacButtonVariant::PrimaryAccent);
        m_partPlaceBtn->SetMinHeightDip(28);
        m_partPlaceBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { placeSelectedPartOnSchematicCanvas(false); });
        r2Btns->Add(m_partPlaceBtn, 1, wxALIGN_CENTER_VERTICAL);

        m_partPlaceAllBtn = new MacToolbarButton(m_partInspCard, wxID_ANY, Wx("全分区"),
                                                 MacIconId::ChipIc, MacButtonVariant::TintedAccent);
        m_partPlaceAllBtn->SetMinHeightDip(28);
        m_partPlaceAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { placeSelectedPartOnSchematicCanvas(true); });
        m_partPlaceAllBtn->Hide();
        r2Btns->Add(m_partPlaceAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(4));
        pInspSz->Add(r2Btns, 0, wxEXPAND | wxALL, FromDIP(10));

        m_partInspCard->SetSizer(pInspSz);
        pSizer->Add(m_partInspCard, 4, wxEXPAND);
        m_partsPage->SetSizer(pSizer);
    }
    m_partsPage->Hide();
    pagesHost->Add(m_partsPage, 1, wxEXPAND);

    // ------------------------------------------------------------------------
    // Page 2: Engineering BOM & Schematic Parameter Batch Updater
    // ------------------------------------------------------------------------
    m_paramsPage = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
    if (m_mode == Mode::Studio)
    {
        auto* sSizer = new wxBoxSizer(wxVERTICAL);

        auto* statsRow     = new wxBoxSizer(wxHORIZONTAL);
        m_schTotalBadge    = new MacStatusBadge(m_paramsPage, Wx("器件 0"), MacBadgeTone::Neutral, false);
        m_schFpBadge       = new MacStatusBadge(m_paramsPage, Wx("封装 0/0"), MacBadgeTone::Success, true);
        m_schBomBadge      = new MacStatusBadge(m_paramsPage, Wx("LCSC 0/0"), MacBadgeTone::Warning, true);
        m_schConflictBadge = new MacStatusBadge(m_paramsPage, Wx("复制冲突 0"), MacBadgeTone::Neutral, true);
        m_schDnpBadge      = new MacStatusBadge(m_paramsPage, Wx("DNP 0"), MacBadgeTone::Neutral, false);
        statsRow->Add(m_schTotalBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        statsRow->Add(m_schFpBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        statsRow->Add(m_schBomBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        statsRow->Add(m_schConflictBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        statsRow->Add(m_schDnpBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_schFilterSeg = new MacSegmentedControl(
            m_paramsPage, wxID_ANY,
            {{MacIconId::None, Wx("全部"), {}}, {MacIconId::None, Wx("缺封装"), {}},
             {MacIconId::None, Wx("缺料号"), {}}, {MacIconId::None, Wx("复制冲突"), {}},
             {MacIconId::None, Wx("仅选中"), {}}});
        m_schFilterSeg->SetSegmentMetricsDip(58, 26);
        m_schFilterSeg->SetOnChanged([this](int idx) {
            m_schFilterMode = idx;
            rebuildSchParamFilteredList();
        });
        statsRow->Add(m_schFilterSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_schSearchCard = new MacCardPanel(m_paramsPage, 7);
        m_schSearchCard->SetMinSize(wxSize(FromDIP(180), -1));
        auto* sScSz     = new wxBoxSizer(wxHORIZONTAL);
        m_schSearchCtrl = new wxTextCtrl(m_schSearchCard, wxID_ANY, wxEmptyString,
                                         wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxTE_PROCESS_ENTER);
        m_schSearchCtrl->SetHint(Wx("筛选位号 / 参数值 / 封装 / LCSC..."));
        m_schSearchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            m_schQuery = SafeUtf8(m_schSearchCtrl->GetValue());
            scheduleSearchRefresh(8u, false);
        });
        m_schSearchCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
            m_schQuery = SafeUtf8(m_schSearchCtrl->GetValue());
            scheduleSearchRefresh(8u, true);
        });
        sScSz->Add(m_schSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(5));
        m_schSearchCard->SetSizer(sScSz);
        statsRow->Add(m_schSearchCard, 1, wxALIGN_CENTER_VERTICAL);
        sSizer->Add(statsRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* actRow = new wxBoxSizer(wxHORIZONTAL);
        m_schForceRematchBtn = new MacToolbarButton(m_paramsPage, wxID_ANY, Wx("按 Value+封装 匹配库信息"),
                                                    MacIconId::SyncEco, MacButtonVariant::PrimaryAccent);
        m_schForceRematchBtn->SetMinHeightDip(26);
        m_schForceRematchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { TriggerForceRematchByValueAndFootprint(false); });
        actRow->Add(m_schForceRematchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_schAutoMatchBtn = new MacToolbarButton(m_paramsPage, wxID_ANY, Wx("补全缺失料号"),
                                                 MacIconId::SyncEco, MacButtonVariant::TintedAccent);
        m_schAutoMatchBtn->SetMinHeightDip(26);
        m_schAutoMatchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { TriggerAutoMatchSchematicFromDb(); });
        actRow->Add(m_schAutoMatchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_schDensityToggleBtn = new MacToolbarButton(m_paramsPage, wxID_ANY, Wx("标准 ⇄ 高密 (_HD)"),
                                                     MacIconId::PcbBoard, MacButtonVariant::Capsule);
        m_schDensityToggleBtn->SetMinHeightDip(26);
        m_schDensityToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleDensityForSelectedSchRow(); });
        actRow->Add(m_schDensityToggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_schSameValBtn = new MacToolbarButton(m_paramsPage, wxID_ANY, Wx("同值联动"),
                                               MacIconId::SyncEco, MacButtonVariant::Capsule);
        m_schSameValBtn->SetMinHeightDip(26);
        m_schSameValBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { propagateSelectedValueGroup(); });
        actRow->Add(m_schSameValBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        actRow->AddStretchSpacer(1);
        m_schRefreshBtn = new MacToolbarButton(m_paramsPage, wxID_ANY, Wx("刷新列表"),
                                               MacIconId::Refresh, MacButtonVariant::Ghost);
        m_schRefreshBtn->SetMinHeightDip(26);
        m_schRefreshBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { reloadSchematicRows(); });
        actRow->Add(m_schRefreshBtn, 0, wxALIGN_CENTER_VERTICAL);
        sSizer->Add(actRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_schTableCard = new MacCardPanel(m_paramsPage, 10);
        auto* tblSz    = new wxBoxSizer(wxVERTICAL);

        m_schHeaderBar = new wxPanel(m_schTableCard, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(28)), wxNO_BORDER | wxCLIP_CHILDREN);
        m_schHeaderBar->SetMinSize(wxSize(-1, FromDIP(28)));
        m_schHeaderBar->SetBackgroundStyle(wxBG_STYLE_PAINT);
        m_schHeaderBar->Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
            wxAutoBufferedPaintDC dc(m_schHeaderBar);
            const MacThemePalette pal = GetMacPalette(m_dark);
            const wxSize          sz  = m_schHeaderBar->GetClientSize();
            dc.SetBackground(wxBrush(pal.subBarBg));
            dc.Clear();
            dc.SetPen(wxPen(pal.hairline, 1));
            dc.DrawLine(0, sz.y - 1, sz.x, sz.y - 1);
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            const wxFont hf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD);
            gc->SetFont(hf, pal.textSecondary);
            const int x0     = FromDIP(10);
            const int xSheet = x0 + FromDIP(60);
            const int xVal   = xSheet + FromDIP(90);
            const int xFp    = xVal + FromDIP(95);
            const int xLcsc  = xFp + FromDIP(185);
            const int xMpn   = xLcsc + FromDIP(92);
            const int xSpecs = xMpn + FromDIP(165);
            const int xStat  = sz.x - FromDIP(10 + 74);
            const int y      = FromDIP(6);
            gc->DrawText(Wx("位号"), x0, y);
            gc->DrawText(Wx("图纸"), xSheet, y);
            gc->DrawText(Wx("参数值"), xVal, y);
            gc->DrawText(Wx("封装 (点选替换)"), xFp, y);
            gc->DrawText(Wx("LCSC"), xLcsc, y);
            gc->DrawText(Wx("MPN / 厂商"), xMpn, y);
            if (xStat > xSpecs + FromDIP(40)) gc->DrawText(Wx("规格"), xSpecs, y);
            gc->DrawText(Wx("状态"), xStat, y);
        });
        tblSz->Add(m_schHeaderBar, 0, wxEXPAND);

        m_schListBox = new SchParamsListBox(this, m_schTableCard);
        tblSz->Add(m_schListBox, 1, wxEXPAND | wxALL, FromDIP(2));
        m_schTableCard->SetSizer(tblSz);
        sSizer->Add(m_schTableCard, 1, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_schEditCard = new MacCardPanel(m_paramsPage, 8);
        auto* edWrap  = new wxBoxSizer(wxVERTICAL);

        auto* r1 = new wxBoxSizer(wxHORIZONTAL);
        m_schEditRefLbl = new wxStaticText(m_schEditCard, wxID_ANY, Wx("未选择器件"),
                                           wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        wxFont rf = m_schEditRefLbl->GetFont();
        rf.SetWeight(wxFONTWEIGHT_BOLD);
        m_schEditRefLbl->SetFont(rf);
        m_schEditRefLbl->SetMinSize(wxSize(FromDIP(145), -1));
        r1->Add(m_schEditRefLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        r1->Add(new wxStaticText(m_schEditCard, wxID_ANY, Wx("参数值:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_schEditValCtrl = new wxTextCtrl(m_schEditCard, wxID_ANY);
        m_schEditValCtrl->SetMinSize(wxSize(FromDIP(110), -1));
        m_schEditValCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { syncEditorToSelectedSchRow(); });
        r1->Add(m_schEditValCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        r1->Add(new wxStaticText(m_schEditCard, wxID_ANY, Wx("封装:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_schEditFpCtrl = new wxTextCtrl(m_schEditCard, wxID_ANY);
        m_schEditFpCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { syncEditorToSelectedSchRow(); });
        r1->Add(m_schEditFpCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_schEditPickFpBtn = new MacToolbarButton(m_schEditCard, wxID_ANY, Wx("选封装..."),
                                                  MacIconId::PcbBoard, MacButtonVariant::Capsule);
        m_schEditPickFpBtn->SetMinHeightDip(24);
        m_schEditPickFpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { pickFootprintForSelectedSchRow(); });
        r1->Add(m_schEditPickFpBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_schEditMatchBtn = new MacToolbarButton(m_schEditCard, wxID_ANY, Wx("匹配料号"),
                                                 MacIconId::SyncEco, MacButtonVariant::Capsule);
        m_schEditMatchBtn->SetMinHeightDip(24);
        m_schEditMatchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { matchLibraryPartForSelectedSchRow(); });
        r1->Add(m_schEditMatchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_schToggleDnpBtn = new MacToolbarButton(m_schEditCard, wxID_ANY, Wx("DNP"),
                                                 MacIconId::None, MacButtonVariant::Ghost);
        m_schToggleDnpBtn->SetMinHeightDip(24);
        m_schToggleDnpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleDnpForSelectedSchRow(); });
        r1->Add(m_schToggleDnpBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_schWritebackToggleBtn = new MacToolbarButton(m_schEditCard, wxID_ANY, Wx("自动回写库"),
                                                       MacIconId::Save, MacButtonVariant::Capsule);
        m_schWritebackToggleBtn->SetMinHeightDip(24);
        m_schWritebackToggleBtn->SetActive(m_schAutoWritebackToDb);
        m_schWritebackToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            SetAutoWritebackToDbEnabled(!m_schAutoWritebackToDb);
        });
        r1->Add(m_schWritebackToggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_schWritebackNowBtn = new MacToolbarButton(m_schEditCard, wxID_ANY, Wx("立即回写"),
                                                    MacIconId::Refresh, MacButtonVariant::TintedAccent);
        m_schWritebackNowBtn->SetMinHeightDip(24);
        m_schWritebackNowBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const int wb = WritebackDirtyOrSelectedSchematicToDb(false);
            if (wb > 0)
            {
                rebuildPartList();
                setStatusMessage(Wx("已回写 " + std::to_string(wb) + " 项至本地库"));
            }
            else
            {
                setStatusMessage(Wx("请先选择有效器件"), true);
            }
        });
        r1->Add(m_schWritebackNowBtn, 0, wxALIGN_CENTER_VERTICAL);
        edWrap->Add(r1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        auto* r2 = new wxBoxSizer(wxHORIZONTAL);
        auto addInline = [&](const char* lbl, wxTextCtrl*& ctrl, int minW) {
            r2->Add(new wxStaticText(m_schEditCard, wxID_ANY, Wx(lbl)), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            ctrl = new wxTextCtrl(m_schEditCard, wxID_ANY);
            ctrl->SetMinSize(wxSize(FromDIP(minW), -1));
            ctrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { syncEditorToSelectedSchRow(); });
            r2->Add(ctrl, (minW <= 120) ? 0 : 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        };
        addInline("LCSC:", m_schEditLcscCtrl, 95);
        addInline("MPN:", m_schEditMpnCtrl, 145);
        addInline("厂商:", m_schEditMfrCtrl, 115);
        addInline("规格:", m_schEditSpecsCtrl, 160);
        edWrap->Add(r2, 0, wxEXPAND | wxALL, FromDIP(8));

        m_schEditCard->SetSizer(edWrap);
        sSizer->Add(m_schEditCard, 0, wxEXPAND);
        m_paramsPage->SetSizer(sSizer);
    }
    m_paramsPage->Hide();
    pagesHost->Add(m_paramsPage, 1, wxEXPAND);

    root->Add(pagesHost, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 3. Footer Bar
    {
        auto* footRow = new wxBoxSizer(wxHORIZONTAL);
        m_importToastBadge = new MacStatusBadge(this, Wx("✓ 导入成功"), MacBadgeTone::Success, true);
        m_importToastBadge->Hide();
        footRow->Add(m_importToastBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_statusLabel = new wxStaticText(this, wxID_ANY, wxEmptyString,
                                         wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        footRow->Add(m_statusLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        if (m_mode == Mode::FootprintPicker)
        {
            m_nativeFallbackBtn = new MacToolbarButton(this, wxID_ANY, Wx("原生浏览器..."),
                                                       MacIconId::None, MacButtonVariant::Ghost);
            m_nativeFallbackBtn->SetMinHeightDip(30);
            m_nativeFallbackBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                m_pickerFallbackNative = true;
                EndModal(wxID_CANCEL);
            });
            footRow->Add(m_nativeFallbackBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            auto* cancelBtn = new MacToolbarButton(this, wxID_CANCEL, Wx("取消"),
                                                   MacIconId::None, MacButtonVariant::Capsule);
            cancelBtn->SetMinHeightDip(30);
            cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
            footRow->Add(cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_primaryCloseBtn = new MacToolbarButton(this, wxID_OK, Wx("选用封装"),
                                                     MacIconId::PcbBoard, MacButtonVariant::PrimaryAccent);
            m_primaryCloseBtn->SetMinHeightDip(30);
            m_primaryCloseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { applySelectedFootprintOrPick(); });
            footRow->Add(m_primaryCloseBtn, 0, wxALIGN_CENTER_VERTICAL);
        }
        else
        {
            m_ioJsonBtn = new MacToolbarButton(this, wxID_ANY, Wx("备份 / 导入..."),
                                               MacIconId::OpenFolder, MacButtonVariant::Capsule);
            m_ioJsonBtn->SetMinHeightDip(28);
            m_ioJsonBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptImportOrExportCatalog(); });
            footRow->Add(m_ioJsonBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_exportBomBtn = new MacToolbarButton(this, wxID_ANY, Wx("导出 BOM..."),
                                                  MacIconId::FabPackage, MacButtonVariant::Capsule);
            m_exportBomBtn->SetMinHeightDip(28);
            m_exportBomBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptExportPrecisionBom(); });
            footRow->Add(m_exportBomBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_applySchBtn = new MacToolbarButton(this, wxID_ANY, Wx("应用到原理图"),
                                                 MacIconId::Save, MacButtonVariant::TintedAccent);
            m_applySchBtn->SetMinHeightDip(28);
            m_applySchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { (void)ApplySchematicChangesToEditor(false); });
            footRow->Add(m_applySchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_applySyncPcbBtn = new MacToolbarButton(this, wxID_ANY, Wx("应用并同步 PCB (F8)"),
                                                     MacIconId::SyncEco, MacButtonVariant::PrimaryAccent);
            m_applySyncPcbBtn->SetMinHeightDip(28);
            m_applySyncPcbBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { (void)ApplySchematicChangesToEditor(true); });
            footRow->Add(m_applySyncPcbBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            m_primaryCloseBtn = new MacToolbarButton(this, wxID_OK, Wx("关闭"),
                                                     MacIconId::None, MacButtonVariant::Capsule);
            m_primaryCloseBtn->SetMinHeightDip(28);
            m_primaryCloseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (IsModal())
                {
                    if (m_uiAlive) m_uiAlive->RequestClose();
                    EndModal(wxID_OK);
                }
                else
                {
                    Hide();
                    if (m_host) m_host->NotifyPartsLibraryWindowHidden();
                }
            });
            footRow->Add(m_primaryCloseBtn, 0, wxALIGN_CENTER_VERTICAL);
        }

        root->Add(footRow, 0, wxEXPAND | wxALL, FromDIP(12));
    }

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& aEvt) {
        m_searchDebounceTimer.Stop();
        const bool appClosing =
            (m_host && m_host->IsAppClosing()) || (PgmOrNull() && Pgm().m_Quitting);
        if (IsModal())
        {
            if (m_uiAlive) m_uiAlive->RequestClose();
            EndModal(wxID_CANCEL);
        }
        else if (m_mode == Mode::Studio && aEvt.CanVeto() && !appClosing)
        {
            Hide();
            if (m_host) m_host->NotifyPartsLibraryWindowHidden();
            aEvt.Veto();
        }
        else
        {
            if (m_uiAlive) m_uiAlive->RequestClose();
            Hide();
            aEvt.Skip();
        }
    });

    SetSizer(root);
    // Clamp initial Studio/Picker height cleanly to 780 DIP instead of letting hidden/multi-row
    // inspector sizers inflate GetBestSize().y to 1860+ px on 4K HiDPI displays!
    {
        int dIdx = wxDisplay::GetFromWindow(GetParent() ? GetParent() : this);
        if (dIdx < 0) dIdx = 0;
        wxRect work = wxDisplay(static_cast<unsigned>(dIdx)).GetClientArea();
        if (work.width <= 0 || work.height <= 0)
            work = wxRect(0, 0, FromDIP(1440), FromDIP(900));
        const int maxW = std::max(480, work.width - FromDIP(36));
        const int maxH = std::max(420, work.height - FromDIP(48));
        const wxSize minPx(std::min(FromDIP(960), maxW), std::min(FromDIP(600), maxH));
        SetMinSize(minPx);
        const int targetW = std::clamp(FromDIP(1280), minPx.x, maxW);
        const int targetH = std::clamp(FromDIP(780), minPx.y, maxH);
        wxPoint pos(work.x + (work.width - targetW) / 2, work.y + (work.height - targetH) / 2);
        if (wxWindow* p = GetParent(); p && p->IsShown())
        {
            const wxRect pr = p->GetScreenRect();
            if (pr.width > 0 && pr.height > 0)
            {
                pos.x = std::clamp(pr.x + (pr.width - targetW) / 2, work.x, std::max(work.x, work.GetRight() - targetW));
                pos.y = std::clamp(pr.y + (pr.height - targetH) / 2, work.y, std::max(work.y, work.GetBottom() - targetH));
            }
        }
        SetSize(pos.x, pos.y, targetW, targetH);
        Layout();
    }

    // Populate ONLY the single initially visible tab for instant sub-60ms dialog open!
    // Inactive tabs (Symbols, Footprints, or Schematic BOM Sync) populate on first tab click.
    if (m_mode == Mode::Studio)
    {
        if (aInitialTabOrFpid == "footprints")
        {
            m_globalLibMode = 1;
            SelectMainTab(0);
        }
        else if (aInitialTabOrFpid == "symbols")
        {
            m_globalLibMode = 0;
            SelectMainTab(0);
        }
        else if (aInitialTabOrFpid == "params")
        {
            SelectMainTab(2);
        }
        else
        {
            SelectMainTab(1);  // Default Studio open -> 器件库!
        }
    }
    else
    {
        m_globalLibMode = 1;
        SelectMainTab(0);
    }

    // Theme ONLY the shell chrome + the single initially visible tab (~55 controls) on open;
    // inactive tabs (~170 hidden controls) are themed lazily on first tab switch!
    applyTheme(m_dark);
    if (m_host)
    {
        setStatusMessage(Wx("库目录: " + PathToUtf8(m_host->GetUserLibraryRoot())));
    }
}

LIXTEEN_PARTS_DB_DIALOG::~LIXTEEN_PARTS_DB_DIALOG()
{
    m_searchDebounceTimer.Stop();
    if (m_uiAlive) m_uiAlive->RequestClose();
    joinWorker();
}

void LIXTEEN_PARTS_DB_DIALOG::scheduleSearchRefresh(std::uint32_t aMaskBit, bool aImmediate)
{
    m_pendingSearchMask |= aMaskBit;
    if (aImmediate)
    {
        m_searchDebounceTimer.Stop();
        flushPendingSearchRefresh();
    }
    else
    {
        m_searchDebounceTimer.StartOnce(120);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::flushPendingSearchRefresh()
{
    if (IsBeingDeleted() || m_pendingSearchMask == 0) return;
    const std::uint32_t mask = m_pendingSearchMask;
    m_pendingSearchMask      = 0;

    if (mask & 1u)
    {
        rebuildFootprintDynamicFacets();
        rebuildFootprintList();
    }
    if (mask & 2u)
    {
        m_partsTabPopulated = true;
        rebuildDynamicCategoryFilters();
        rebuildPartList();
    }
    if (mask & 4u)
    {
        m_symTabPopulated = true;
        rebuildGlobalSymbolList();
    }
    if (mask & 8u)
    {
        rebuildSchParamFilteredList();
    }
}

void LIXTEEN_PARTS_DB_DIALOG::ensureActiveTabPopulated()
{
    if (m_activeTab == 0 && m_globalLibMode == 1 && !m_fpTabPopulated)
    {
        m_fpTabPopulated = true;
        rebuildFootprintDynamicFacets();
        rebuildFootprintList();
    }
    else if (m_activeTab == 0 && m_globalLibMode == 0 && !m_symTabPopulated)
    {
        m_symTabPopulated = true;
        rebuildGlobalSymbolList();
    }
    else if (m_activeTab == 1 && !m_partsTabPopulated)
    {
        m_partsTabPopulated = true;
        rebuildCategoryTree();
        rebuildDynamicCategoryFilters();
        rebuildPartList();
    }
    else if (m_activeTab == 2 && m_mode == Mode::Studio && !m_schTabPopulated)
    {
        m_schTabPopulated = true;
        reloadSchematicRows();
    }
}

void LIXTEEN_PARTS_DB_DIALOG::joinWorker()
{
    if (m_worker.joinable())
    {
        m_worker.join();
    }
}

void LIXTEEN_PARTS_DB_DIALOG::ensureTabSubtreeThemed(int aTabIndex)
{
    if (aTabIndex < 0 || aTabIndex > 2) return;
    if (m_tabSubtreeThemed[aTabIndex]) return;
    wxWindow* page = (aTabIndex == 0) ? m_footprintsPage
                                      : ((aTabIndex == 1) ? m_partsPage : m_paramsPage);
    if (!page) return;
    m_tabSubtreeThemed[aTabIndex] = true;

    const MacThemePalette pal = GetMacPalette(m_dark);
    LixteenApplyUiFontToWindowTree(page);
    SyncWindowSubtreeExplorerTheme(page, m_dark);

    std::function<void(wxWindow*, const wxColour&)> themeWalk =
        [&](wxWindow* win, const wxColour& parentBg) {
            if (!win) return;
            wxColour myBg = parentBg;
            if (auto* card = dynamic_cast<MacCardPanel*>(win))
            {
                myBg = pal.surfaceBg;
                card->SetCardColours(myBg, pal.hairline);
            }
            else if (win == m_schHeaderBar)
            {
                myBg = pal.subBarBg;
                win->SetBackgroundColour(myBg);
            }
            else if (win == m_footprintsPage || win == m_partsPage || win == m_paramsPage ||
                     win == m_globalSymPanel || win == m_globalFpPanel || win == m_fpFacetRowPanel)
            {
                myBg = pal.chromeBg;
                win->SetBackgroundColour(myBg);
            }
            else if (win == m_partSymUnitBar || win == m_symInspUnitBar || win == m_partEditPanel ||
                     win == m_dynFilterPanel || win == m_partAvlListPanel)
            {
                myBg = pal.surfaceBg;
                win->SetBackgroundColour(myBg);
            }
            else if (auto* btn = dynamic_cast<MacToolbarButton*>(win))
            {
                btn->SetBackgroundColour(parentBg);
                btn->ApplyTheme(m_dark);
            }
            else if (auto* seg = dynamic_cast<MacSegmentedControl*>(win))
            {
                seg->SetBackgroundColour(parentBg);
                seg->ApplyTheme(m_dark);
            }
            else if (auto* bdg = dynamic_cast<MacStatusBadge*>(win))
            {
                bdg->SetBackgroundColour(parentBg);
                bdg->ApplyTheme(m_dark);
            }
            else if (auto* lbl = dynamic_cast<wxStaticText*>(win))
            {
                lbl->SetBackgroundColour(parentBg);
                lbl->SetForegroundColour(lbl == m_hintLbl || lbl == m_fpInspMeta ||
                                                 lbl == m_fpInspPartsLbl || lbl == m_partMarketLbl ||
                                                 lbl == m_symInspMeta || lbl == m_symInspReuseLbl
                                             ? pal.textSecondary
                                             : pal.textPrimary);
            }
            else if (auto* txt = dynamic_cast<wxTextCtrl*>(win))
            {
                txt->SetBackgroundColour(pal.surfaceBg);
                txt->SetForegroundColour(pal.textPrimary);
            }
            else if (auto* prv = dynamic_cast<FootprintPreviewCanvas*>(win))
                prv->ApplyTheme(m_dark);
            else if (auto* spv = dynamic_cast<PartSymbolPreviewCanvas*>(win))
                spv->ApplyTheme(m_dark);
            else if (auto* ssp = dynamic_cast<StructuredSpecPanel*>(win))
                ssp->ApplyTheme(m_dark);
            else if (auto* lens = dynamic_cast<MacSearchIcon*>(win))
                lens->ApplyTheme(m_dark);
            else if (auto* ctLb = dynamic_cast<CategoryTreeListBox*>(win))
                ctLb->ApplyTheme(m_dark);
            else if (auto* symLb = dynamic_cast<GlobalSymbolListBox*>(win))
                symLb->ApplyTheme(m_dark);
            else if (auto* fpLb = dynamic_cast<FootprintListBox*>(win))
                fpLb->ApplyTheme(m_dark);
            else if (auto* ptLb = dynamic_cast<PartsListBox*>(win))
                ptLb->ApplyTheme(m_dark);
            else if (auto* schLb = dynamic_cast<SchParamsListBox*>(win))
                schLb->ApplyTheme(m_dark);

            for (wxWindowList::compatibility_iterator node = win->GetChildren().GetFirst();
                 node; node = node->GetNext())
            {
                themeWalk(node->GetData(), myBg);
            }
        };

    themeWalk(page, pal.chromeBg);
    if (aTabIndex == 0)
    {
        if (m_symSearchCard) m_symSearchCard->SetCardColours(pal.surfaceBg, pal.btnCapsuleBorder);
        if (m_fpSearchCard) m_fpSearchCard->SetCardColours(pal.surfaceBg, pal.btnCapsuleBorder);
    }
    else if (aTabIndex == 1)
    {
        if (m_partSearchCard) m_partSearchCard->SetCardColours(pal.surfaceBg, pal.btnCapsuleBorder);
    }
    else if (aTabIndex == 2)
    {
        if (m_schSearchCard) m_schSearchCard->SetCardColours(pal.surfaceBg, pal.btnCapsuleBorder);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::applyTheme(bool aDark)
{
    m_dark = aDark;
    m_tabSubtreeThemed[0] = false;
    m_tabSubtreeThemed[1] = false;
    m_tabSubtreeThemed[2] = false;

    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, aDark);

    // Theme top-level header/footer direct children without recursing into hidden tab pages
    for (wxWindowList::compatibility_iterator node = GetChildren().GetFirst();
         node; node = node->GetNext())
    {
        wxWindow* ch = node->GetData();
        if (!ch || ch == m_footprintsPage || ch == m_partsPage || ch == m_paramsPage)
            continue;
        LixteenApplyUiFontToWindowTree(ch);
        SyncWindowSubtreeExplorerTheme(ch, aDark);
        if (auto* btn = dynamic_cast<MacToolbarButton*>(ch))
        {
            btn->SetBackgroundColour(pal.chromeBg);
            btn->ApplyTheme(aDark);
        }
        else if (auto* seg = dynamic_cast<MacSegmentedControl*>(ch))
        {
            seg->SetBackgroundColour(pal.chromeBg);
            seg->ApplyTheme(aDark);
        }
        else if (auto* bdg = dynamic_cast<MacStatusBadge*>(ch))
        {
            bdg->SetBackgroundColour(pal.chromeBg);
            bdg->ApplyTheme(aDark);
        }
        else if (auto* lbl = dynamic_cast<wxStaticText*>(ch))
        {
            lbl->SetBackgroundColour(pal.chromeBg);
            lbl->SetForegroundColour(lbl == m_hintLbl || lbl == m_statusLabel ? pal.textSecondary : pal.textPrimary);
        }
    }

    ensureTabSubtreeThemed(m_activeTab);
    Refresh(false);
}

void LIXTEEN_PARTS_DB_DIALOG::setStatusMessage(const wxString& aMsg, bool aWarn, bool aSuccess)
{
    if (m_importToastBadge && !aSuccess && m_importToastBadge->IsShown())
    {
        m_importToastBadge->Hide();
        Layout();
    }
    if (!m_statusLabel) return;
    const MacThemePalette pal = GetMacPalette(m_dark);
    m_statusLabel->SetForegroundColour(aWarn ? pal.statusAmber : (aSuccess ? pal.statusGreen : pal.textSecondary));
    m_statusLabel->SetLabel(aMsg);
}

void LIXTEEN_PARTS_DB_DIALOG::showImportSuccessBanner(const wxString& aBadgeText, const wxString& aMsg)
{
    if (m_importToastBadge)
    {
        m_importToastBadge->SetBadge(aBadgeText, MacBadgeTone::Success, true);
        m_importToastBadge->Show();
    }
    setStatusMessage(aMsg, false, true);
    Layout();
}

// ============================================================================
// Flat Top Tab Mapping (Backward-Compatible with SelectMainTab / SubMode)
// ============================================================================
void LIXTEEN_PARTS_DB_DIALOG::selectVisualTab(int aVisualIndex)
{
    if (m_mode == Mode::FootprintPicker)
    {
        if (aVisualIndex == 0)
        {
            m_activeTab     = 0;
            m_globalLibMode = 1;
        }
        else
        {
            m_activeTab = 1;
        }
    }
    else
    {
        if (aVisualIndex == 0)
        {
            m_activeTab = 1;  // 器件库
        }
        else if (aVisualIndex == 1)
        {
            m_activeTab     = 0;
            m_globalLibMode = 0;  // 符号库
        }
        else if (aVisualIndex == 2)
        {
            m_activeTab     = 0;
            m_globalLibMode = 1;  // 封装库
        }
        else
        {
            m_activeTab = 2;  // 工程 BOM
        }
    }
    ensureActiveTabPopulated();
    updateGlobalLibSubMode();
    updateActiveTabLayout();
}

void LIXTEEN_PARTS_DB_DIALOG::syncVisualTabSelection()
{
    if (!m_mainTabs) return;
    int visIdx = 0;
    if (m_mode == Mode::FootprintPicker)
    {
        visIdx = (m_activeTab == 1) ? 1 : 0;
    }
    else
    {
        if (m_activeTab == 1) visIdx = 0;
        else if (m_activeTab == 0) visIdx = (m_globalLibMode == 1) ? 2 : 1;
        else visIdx = 3;
    }
    if (m_mainTabs->GetSelectedIndex() != visIdx)
    {
        m_mainTabs->SetSelectedIndex(visIdx);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::SelectMainTab(int aTabIndex)
{
    const int maxTab = (m_mode == Mode::FootprintPicker) ? 1 : 2;
    m_activeTab      = std::clamp(aTabIndex, 0, maxTab);
    ensureActiveTabPopulated();
    syncVisualTabSelection();
    updateGlobalLibSubMode();
    updateActiveTabLayout();
}

void LIXTEEN_PARTS_DB_DIALOG::SelectGlobalLibSubMode(int aMode)
{
    m_globalLibMode = (m_mode == Mode::FootprintPicker) ? 1 : std::clamp(aMode, 0, 1);
    ensureActiveTabPopulated();
    syncVisualTabSelection();
    updateGlobalLibSubMode();
}

void LIXTEEN_PARTS_DB_DIALOG::updateGlobalLibSubMode()
{
    if (m_globalSymPanel) m_globalSymPanel->Show(m_globalLibMode == 0);
    if (m_globalFpPanel) m_globalFpPanel->Show(m_globalLibMode == 1);
    if (m_footprintsPage) m_footprintsPage->Layout();
    Layout();
    Refresh(false);
}

void LIXTEEN_PARTS_DB_DIALOG::updateActiveTabLayout()
{
    ensureTabSubtreeThemed(m_activeTab);
    if (m_footprintsPage) m_footprintsPage->Show(m_activeTab == 0);
    if (m_partsPage) m_partsPage->Show(m_activeTab == 1);
    if (m_paramsPage) m_paramsPage->Show(m_activeTab == 2 && m_mode == Mode::Studio);

    if (m_exportBomBtn) m_exportBomBtn->Show(m_mode == Mode::Studio);
    if (m_applySchBtn) m_applySchBtn->Show(m_mode == Mode::Studio && m_activeTab == 2);
    if (m_applySyncPcbBtn) m_applySyncPcbBtn->Show(m_mode == Mode::Studio && m_activeTab == 2);

    if (m_host && m_dbBadge)
    {
        const auto& db = m_host->GetPartsDatabase();
        m_dbBadge->SetBadge(
            Wx(std::to_string(db.TotalPartCount()) + " 器件 · " +
               std::to_string(db.TotalSymbolCount()) + " 符号 · " +
               std::to_string(db.TotalFootprintCount()) + " 封装"),
            db.IsSqliteBacked() ? MacBadgeTone::Success : MacBadgeTone::Warning, true);
    }
    Layout();
    Refresh(false);
}

// ============================================================================
// Header Unified Actions, Modals & Embedded Viewers
// ============================================================================
void LIXTEEN_PARTS_DB_DIALOG::openImportNewMenu()
{
    if (!m_hdrImportMenuBtn) return;
    std::vector<LixteenMenuEntry> items;
    auto addAction = [&](const char* lbl, MacIconId ic, std::function<void()> fn) {
        LixteenMenuEntry e;
        e.label  = Wx(lbl);
        e.icon   = ic;
        e.action = std::move(fn);
        items.push_back(std::move(e));
    };

    addAction("立创商城浏览与导入...", MacIconId::SmartImport, [this]() { openLcscBrowserDialog(); });
    addAction("立创编号直导...", MacIconId::ChipIc, [this]() { openLcscImportDialog(); });
    addAction("工程一键入库...", MacIconId::OpenFolder, [this]() { openProjectIngestDialog(); });
    addAction("规格书建库...", MacIconId::DocumentSheet, [this]() { openDatasheetAiDialog(); });
    {
        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(sep));
    }
    addAction("IPC-7351 封装向导...", MacIconId::PcbBoard, [this]() {
        if (!m_host) return;
        LIXTEEN_FOOTPRINT_WIZARD_DIALOG dlg(this, m_host);
        if (dlg.ShowModal() == wxID_OK && !dlg.GetCreatedFootprintId().empty())
        {
            m_selectedFpId = dlg.GetCreatedFootprintId();
            m_host->RefreshAllPartsLibraryViews();
            SelectGlobalLibSubMode(1);
            SelectMainTab(0);
        }
    });
    addAction("制表符号向导...", MacIconId::DesignRules, [this]() {
        if (!m_host) return;
        LIXTEEN_SYMBOL_WIZARD_DIALOG dlg(this, m_host);
        if (dlg.ShowModal() == wxID_OK)
        {
            m_host->RefreshAllPartsLibraryViews();
            if (!dlg.GetCreatedPartId().empty())
            {
                m_selectedPartId = dlg.GetCreatedPartId();
                SelectMainTab(1);
            }
            else
            {
                SelectGlobalLibSubMode(0);
                SelectMainTab(0);
            }
        }
    });
    addAction("新建自定义器件", MacIconId::PlaceComponent, [this]() {
        SelectMainTab(1);
        m_selectedPartId.clear();
        m_partEditMode = true;
        updatePartInspectorEditMode();
        if (m_edPartIdCtrl) m_edPartIdCtrl->SetValue(Wx("USR_PART_NEW"));
        if (m_edPartValCtrl) m_edPartValCtrl->SetValue(wxEmptyString);
        if (m_edPartHeightCtrl) m_edPartHeightCtrl->SetValue(wxEmptyString);
        if (m_edPartLcscCtrl) m_edPartLcscCtrl->SetValue(Wx("C"));
        if (m_edPartMpnCtrl) m_edPartMpnCtrl->SetValue(wxEmptyString);
        if (m_edPartMfrCtrl) m_edPartMfrCtrl->SetValue(wxEmptyString);
        if (m_edPartSpecsCtrl) m_edPartSpecsCtrl->SetValue(wxEmptyString);
        setStatusMessage(Wx("请填写右侧参数并点击保存"));
    });
    addAction("新建自定义分类...", MacIconId::None, [this]() {
        openCreateOrEditCategoryDialog({}, m_partCategory);
    });

    ShowLixteenPopupMenu(m_hdrImportMenuBtn, items, wxPoint(0, m_hdrImportMenuBtn->GetSize().y + 2));
}

void LIXTEEN_PARTS_DB_DIALOG::openLcscBrowserDialog(const std::string& aInitialQuery,
                                                    const std::string& aTargetPartIdForAlt)
{
    if (!m_host || m_webModalActive) return;
    m_webModalActive = true;
    LIXTEEN_LCSC_BROWSER_DIALOG dlg(this, m_host, aInitialQuery, aTargetPartIdForAlt);
    dlg.ShowModal();
    m_webModalActive = false;
    if (dlg.DidMutateLibrary())
    {
        if (!dlg.GetLastImportedPartId().empty() && aTargetPartIdForAlt.empty())
            m_selectedPartId = dlg.GetLastImportedPartId();
        RefreshDatabaseViews();
        const int cnt = dlg.GetImportedCount();
        const wxString badge = cnt > 1
                                   ? Wx("✓ 导入成功 " + std::to_string(cnt) + " 项")
                                   : Wx("✓ 导入成功");
        const wxString detail = !dlg.GetLastImportedPartId().empty()
                                    ? Wx("已从立创商城导入并更新本地库：" + dlg.GetLastImportedPartId())
                                    : Wx("已从立创商城更新本地库");
        showImportSuccessBanner(badge, detail);
    }
}

void LIXTEEN_PARTS_DB_DIALOG::openLcscImportDialog()
{
    if (!m_host) return;
    LIXTEEN_LCSC_IMPORT_DIALOG dlg(this, m_host);
    if (dlg.ShowModal() == wxID_OK || dlg.DidImportAny())
    {
        if (!dlg.GetImportedPartId().empty())
            m_selectedPartId = dlg.GetImportedPartId();
        m_host->RefreshAllPartsLibraryViews();
        updateActiveTabLayout();
        const size_t cnt = dlg.GetImportedLcscCodes().size();
        const wxString badge = cnt > 1
                                   ? Wx("✓ 导入成功 " + std::to_string(cnt) + " 项")
                                   : Wx("✓ 导入成功");
        showImportSuccessBanner(badge, Wx("已导入统一库：" + dlg.GetImportedPartId()));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::openProjectIngestDialog()
{
    if (!m_host) return;
    LIXTEEN_PROJECT_LIB_INGEST_DIALOG dlg(this, m_host);
    if (dlg.ShowModal() == wxID_OK)
    {
        const auto& s = dlg.GetCommitSummary();
        m_host->RefreshAllPartsLibraryViews();
        updateActiveTabLayout();
        showImportSuccessBanner(
            Wx("✓ 导入成功"),
            Wx("工程入库完成：封装 +" + std::to_string(s.footprints_added) +
               "/更新 " + std::to_string(s.footprints_replaced) +
               "，符号 +" + std::to_string(s.symbols_added) +
               "/更新 " + std::to_string(s.symbols_replaced)));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::openDatasheetAiDialog()
{
    if (!m_host) return;
    LIXTEEN_DATASHEET_AI_DIALOG dlg(this, m_host);
    if (dlg.ShowModal() == wxID_OK)
    {
        if (!dlg.GetSavedPartId().empty())
            m_selectedPartId = dlg.GetSavedPartId();
        m_host->RefreshAllPartsLibraryViews();
        updateActiveTabLayout();
        showImportSuccessBanner(Wx("✓ 导入成功"), Wx("规格书建库完成：" + dlg.GetSavedPartId()));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::openLibrarySettingsDialog()
{
    if (!m_host) return;
    if (m_uiAlive) m_uiAlive->cancel.store(true, std::memory_order_release);
    joinWorker();
    m_quoteBusy.store(false);
    if (m_partRefreshQuoteBtn) m_partRefreshQuoteBtn->Enable(true);
    if (ShowLibrarySettingsModal(this, m_host))
    {
        RefreshDatabaseViews();
        setStatusMessage(Wx("已切换库目录: " + PathToUtf8(m_host->GetUserLibraryRoot())));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::openPdfViewerForPart(const library::PartRecord& aPart)
{
    if (!m_host || m_webModalActive) return;
    std::string src;
    if (!aPart.datasheet_local_path.empty() && wxFileExists(Wx(aPart.datasheet_local_path)))
        src = aPart.datasheet_local_path;
    else if (!aPart.datasheet_url.empty() && aPart.datasheet_url.find("item.szlcsc.com") == std::string::npos)
        src = aPart.datasheet_url;

    if (src.empty())
    {
        if (!aPart.lcsc_part.empty())
        {
            setStatusMessage(Wx("该器件暂无直链 PDF，已在内嵌立创商城定位 " + aPart.lcsc_part));
            openLcscBrowserDialog("https://so.szlcsc.com/global.html?k=" + aPart.lcsc_part);
            return;
        }
        setStatusMessage(Wx("当前器件暂无规格书链接，可点击「编辑」补充或点击「核查→联网核验」拉取"), true);
        return;
    }
    m_webModalActive = true;
    LIXTEEN_PDF_VIEWER_DIALOG dlg(this, m_host, src, FormatCleanPartDisplayName(aPart), aPart.part_id);
    dlg.ShowModal();
    m_webModalActive = false;
}

void LIXTEEN_PARTS_DB_DIALOG::openLrcVerifyDialog(const std::string& aPartId,
                                                  const std::string& aSymbolId,
                                                  const std::string& aFootprintId,
                                                  const std::string& aCategory,
                                                  const std::string& aSourceKind)
{
    if (!m_host) return;
    LrcVerifyModalRequest req;
    req.part_id      = aPartId;
    req.symbol_id    = aSymbolId;
    req.footprint_id = aFootprintId;
    req.category     = aCategory;
    req.source_kind  = aSourceKind;
    req.title        = !aPartId.empty() ? aPartId : (!aSymbolId.empty() ? aSymbolId : aFootprintId);
    if (ShowLrcVerifyAndSignOffModal(this, m_host, req))
    {
        RefreshDatabaseViews();
        setStatusMessage(Wx("已完成人工校验签核"));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::promptRepartitionSymbol(const std::string& aSymbolId, wxWindow* aAnchorBtn)
{
    if (!m_host || aSymbolId.empty() || !aAnchorBtn) return;
    const std::string symPath = m_host->ResolveGlobalSymbolLibPath(aSymbolId);
    if (symPath.empty())
    {
        setStatusMessage(Wx("当前符号未定位到本地 .kicad_sym 文件，无法分区调整"), true);
        return;
    }
    const std::string symName = StripLibPrefix(aSymbolId);
    std::vector<LixteenMenuEntry> items;
    auto addPartChoice = [&](const char* lbl, int targetUnits) {
        LixteenMenuEntry e;
        e.label  = Wx(lbl);
        e.action = [this, aSymbolId, symPath, symName, targetUnits]() {
            std::string err;
            if (!library::RepartitionSymbolInKiCadLib(PathFromUtf8(symPath), symName, targetUnits, &err))
            {
                setStatusMessage(Wx("分区调整失败: " + err), true);
                return;
            }
            const std::string libNick = ExtractLibNick(aSymbolId);
            if (!libNick.empty())
            {
                m_host->SyncAndBroadcastLibraryMutation(libNick, true, false);
            }
            RefreshDatabaseViews();
            setStatusMessage(Wx("已将符号 " + symName + " 重建为 " + std::to_string(targetUnits) + " 分区（引脚零丢失）"));
        };
        items.push_back(std::move(e));
    };
    addPartChoice("合并为 1 分区 (单矩形)", 1);
    addPartChoice("拆分为 2 分区 (电源 + 信号)", 2);
    addPartChoice("拆分为 4 分区 (电源 / 端口 / 总线)", 4);
    ShowLixteenPopupMenu(aAnchorBtn, items, wxPoint(0, aAnchorBtn->GetSize().y + 2));
}

void LIXTEEN_PARTS_DB_DIALOG::dockToWorkbenchSidebar()
{
    if (!m_host) return;
    const std::string cat = m_partCategory;
    const std::string qry = m_partQuery;
    if (IsModal())
    {
        if (m_uiAlive) m_uiAlive->RequestClose();
        EndModal(wxID_OK);
    }
    else
    {
        Hide();
    }
    m_host->DockPartsLibraryToSidebar(cat, qry);
}

// ============================================================================
// Left Column: Collapsible 2-Level Category Tree
// ============================================================================
void LIXTEEN_PARTS_DB_DIALOG::rebuildCategoryTree()
{
    if (!m_host || !m_catTreeBox) return;
    const auto& db      = m_host->GetPartsDatabase();
    const auto  allCats = db.ListCategories();

    std::vector<library::PartCategoryRecord> roots;
    std::map<std::string, std::vector<library::PartCategoryRecord>> childrenByParent;
    for (const auto& c : allCats)
    {
        if (c.parent_code.empty()) roots.push_back(c);
        else childrenByParent[c.parent_code].push_back(c);
    }

    int favCount = 0;
    {
        library::PartFilterQuery fq;
        fq.favorites_only = true;
        favCount = static_cast<int>(db.QueryParts(fq).size());
    }

    m_catTreeRows.clear();
    m_catTreeRows.push_back({"", "", "全部器件", 0, static_cast<int>(db.TotalPartCount()), false, false, true});
    m_catTreeRows.push_back({"__fav__", "", "★ 我的收藏", 0, favCount, false, false, true});

    for (const auto& r : roots)
    {
        const int cnt = db.CountPartsInCategoryTree(r.code);
        if (m_catHideEmpty && cnt <= 0 && m_partCategory != r.code && m_partCategory.rfind(r.code + "/", 0) != 0)
            continue;
        const auto chIt     = childrenByParent.find(r.code);
        const bool hasCh    = (chIt != childrenByParent.end() && !chIt->second.empty());
        const bool expanded = m_expandedCategories.count(r.code) != 0;
        m_catTreeRows.push_back({r.code, "", r.display_name, 0, cnt, hasCh, expanded, r.is_builtin});

        if (hasCh && expanded)
        {
            for (const auto& ch : chIt->second)
            {
                const int cCnt = db.CountPartsInCategoryTree(ch.code);
                if (m_catHideEmpty && cCnt <= 0 && m_partCategory != ch.code) continue;
                m_catTreeRows.push_back({ch.code, r.code, ch.display_name, 1, cCnt, false, false, ch.is_builtin});
            }
        }
    }

    m_catTreeBox->RefreshCount();
    const std::string activeKey = m_partFavOnly ? "__fav__" : m_partCategory;
    int selRow = 0;
    for (size_t i = 0; i < m_catTreeRows.size(); ++i)
    {
        if (m_catTreeRows[i].code == activeKey) { selRow = static_cast<int>(i); break; }
    }
    m_catTreeBox->SetSelection(selRow);
}

void LIXTEEN_PARTS_DB_DIALOG::selectCategoryFromTree(const std::string& aCode)
{
    m_partFavOnly = (aCode == "__fav__");
    m_partCategory = m_partFavOnly ? std::string() : aCode;

    // Reset category-scoped dynamic filters when changing category
    m_partPackageFilter.clear();
    m_partValueFilter.clear();
    m_partVinFilter.clear();
    m_partVoutFilter.clear();
    m_partVerifyFilter.clear();
    m_partMinVoltageV = 0.0;
    m_partMinCurrentA = 0.0;
    m_partMaxDcrMohm  = 0.0;
    m_partMinEffPct   = 0.0;
    m_partMaxTolPct   = 0.0;
    m_partMaxRippleMv = 0.0;
    m_partMaxHeightMm = 0.0;
    m_partMinTempC    = 0;
    m_partSpecTag.clear();
    m_partExtraFacets.clear();

    // Auto-expand clicked macro-category if it has children
    if (!m_partCategory.empty() && m_partCategory.find('/') == std::string::npos)
    {
        for (const auto& r : m_catTreeRows)
        {
            if (r.code == m_partCategory && r.has_children && !r.expanded)
            {
                m_expandedCategories.insert(m_partCategory);
                rebuildCategoryTree();
                break;
            }
        }
    }
    rebuildDynamicCategoryFilters();
    rebuildPartList();
}

void LIXTEEN_PARTS_DB_DIALOG::toggleCategoryTreeExpand(const std::string& aCode)
{
    if (m_expandedCategories.count(aCode) != 0) m_expandedCategories.erase(aCode);
    else m_expandedCategories.insert(aCode);
    rebuildCategoryTree();
}

void LIXTEEN_PARTS_DB_DIALOG::openCategoryContextMenu(const CategoryTreeRow& aRow, const wxPoint& aScreenPos)
{
    if (!m_host) return;
    const std::string parentForNew = aRow.code.empty() || aRow.code == "__fav__"
                                         ? std::string()
                                         : (aRow.parent_code.empty() ? aRow.code : aRow.parent_code);
    std::vector<LixteenMenuEntry> items;
    {
        LixteenMenuEntry e;
        e.label  = Wx(parentForNew.empty() ? "新建大类..." : "在此大类下新建子类...");
        e.action = [this, parentForNew]() { openCreateOrEditCategoryDialog({}, parentForNew); };
        items.push_back(std::move(e));
    }
    if (!aRow.code.empty() && aRow.code != "__fav__")
    {
        LixteenMenuEntry eEdit;
        eEdit.label  = Wx("编辑分类与筛选字段...");
        eEdit.action = [this, code = aRow.code, parent = aRow.parent_code]() {
            openCreateOrEditCategoryDialog(code, parent);
        };
        items.push_back(std::move(eEdit));

        if (aRow.code != "custom")
        {
            LixteenMenuEntry sep;
            sep.kind = LixteenMenuEntry::Kind::Separator;
            items.push_back(std::move(sep));

            LixteenMenuEntry eDel;
            eDel.label  = Wx("删除分类（器件迁移至父级/自定义）");
            eDel.tint   = MacSemanticTint::Red;
            eDel.action = [this, code = aRow.code, name = aRow.display_name, parent = aRow.parent_code,
                           isBuiltin = aRow.is_builtin]() {
                if (!m_host) return;
                const std::string target = parent.empty() ? "custom" : parent;
                std::string msg = "确认删除分类「" + name + "」 (" + code + ") 吗？\n该分类及其子分类下的器件会自动迁移至 " + target + "。";
                if (isBuiltin)
                {
                    msg += "\n（这是内置标准分类，删除后重启不会复活，可随时在右上角「库路径→恢复默认内置库」中还原。）";
                }
                if (!ShowLixteenConfirmDialog(this, m_host, "删除分类", msg, "确认删除", true))
                    return;

                std::string err;
                if (m_host->GetPartsDatabase().DeleteCategoryAndMigrateParts(code, target, &err))
                {
                    if (m_partCategory == code || m_partCategory.rfind(code + "/", 0) == 0)
                        m_partCategory = target;
                    rebuildCategoryTree();
                    rebuildDynamicCategoryFilters();
                    rebuildPartList();
                    setStatusMessage(Wx("已删除分类并将器件迁移至 " + target));
                }
                else
                {
                    setStatusMessage(Wx("删除失败: " + err), true);
                }
            };
            items.push_back(std::move(eDel));
        }
    }
    ShowLixteenPopupMenu(this, items, ScreenToClient(aScreenPos));
}

void LIXTEEN_PARTS_DB_DIALOG::openCreateOrEditCategoryDialog(const std::string& aEditCode,
                                                            const std::string& aDefaultParentCode)
{
    if (!m_host) return;
    if (ShowCategoryEditorModal(this, m_host, aEditCode, aDefaultParentCode))
    {
        if (!aDefaultParentCode.empty()) m_expandedCategories.insert(aDefaultParentCode);
        rebuildCategoryTree();
        rebuildDynamicCategoryFilters();
        rebuildPartList();
        setStatusMessage(Wx("已保存自定义分类"));
    }
}

}  // namespace lixteen::wb
