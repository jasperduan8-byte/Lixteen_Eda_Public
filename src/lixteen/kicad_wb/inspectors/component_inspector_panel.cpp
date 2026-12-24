#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "lixteen/pcb/component_dnp_policy.h"

#include <kiway.h>
#include <kiway_mail.h>
#include <wx/vlbox.h>
#include <wx/wrapsizer.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{

std::string ShortFootprintDisplay(const std::string& aFullFp)
{
    if (aFullFp.empty()) return {};
    const size_t colon = aFullFp.rfind(':');
    return (colon == std::string::npos) ? aFullFp : aFullFp.substr(colon + 1);
}

std::string ExtractPackageFamilyTag(const std::string& aFpShort)
{
    const std::string up = [&]() {
        std::string s = aFpShort;
        for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return s;
    }();
    static constexpr const char* kFamilies[] = {
        "FBGA", "TFBGA", "LFBGA", "VFBGA", "WLCSP", "BGA",
        "WQFN", "VQFN", "UFQFN", "QFN", "DFN", "LQFP", "TQFP", "QFP",
        "TSSOP", "SSOP", "MSOP", "SOIC", "SOP", "SOT-223", "SOT-23", "SOT",
        "TO-252", "TO-263", "TO-220", "DIP", "0201", "0402", "0603", "0805", "1206", "1210"
    };
    for (const char* fam : kFamilies)
    {
        if (up.find(fam) != std::string::npos)
        {
            if (std::string(fam).find("BGA") != std::string::npos) return "BGA";
            if (std::string(fam).find("QFN") != std::string::npos) return "QFN";
            return fam;
        }
    }
    return {};
}

/// Two-state colored tactile toggle button ("正常贴装" emerald green / "不贴装" crimson red).
class MountStateToggleBtn final : public wxPanel
{
public:
    enum class Tone
    {
        NormalGreen,
        DnpRed
    };

    MountStateToggleBtn(wxWindow*             aParent,
                        const std::string&    aLabel,
                        Tone                  aTone,
                        bool                  aDark,
                        bool                  aActive,
                        std::function<void()> aOnClick)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_label(wxString::FromUTF8(aLabel))
        , m_tone(aTone)
        , m_dark(aDark)
        , m_active(aActive)
        , m_onClick(std::move(aOnClick))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(68, 26)));
        SetCursor(wxCursor(wxCURSOR_HAND));
        Bind(wxEVT_PAINT, &MountStateToggleBtn::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hover = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hover = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            if (m_onClick) m_onClick();
        });
    }

    void SetActive(bool aActive)
    {
        if (m_active != aActive)
        {
            m_active = aActive;
            Refresh(false);
        }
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
        if (sz.x <= 2 || sz.y <= 2) return;

        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        const bool isEyeCare = (!m_dark && c.chromeBg.Green() > c.chromeBg.Blue() + 4);

        dc.SetBackground(wxBrush(c.cardBg));
        dc.Clear();

        wxColour bg, border, fg, dot;
        if (m_active)
        {
            if (m_tone == Tone::NormalGreen)
            {
                if (m_dark)
                {
                    bg = wxColour(22, 58, 40); border = wxColour(46, 139, 87); fg = wxColour(134, 239, 172); dot = fg;
                }
                else if (isEyeCare)
                {
                    bg = wxColour(220, 238, 225); border = wxColour(142, 201, 162); fg = wxColour(26, 110, 59); dot = fg;
                }
                else
                {
                    bg = wxColour(220, 252, 231); border = wxColour(134, 239, 172); fg = wxColour(21, 128, 61); dot = fg;
                }
            }
            else
            {
                if (m_dark)
                {
                    bg = wxColour(74, 29, 36); border = wxColour(185, 56, 72); fg = wxColour(252, 165, 165); dot = fg;
                }
                else if (isEyeCare)
                {
                    bg = wxColour(251, 220, 220); border = wxColour(230, 158, 158); fg = wxColour(161, 27, 27); dot = fg;
                }
                else
                {
                    bg = wxColour(254, 226, 226); border = wxColour(252, 165, 165); fg = wxColour(185, 28, 28); dot = fg;
                }
            }
        }
        else
        {
            bg     = m_hover ? c.inputFocusBg : c.inputBg;
            border = m_hover ? c.cardBorder : c.inputBorder;
            fg     = m_hover ? c.textPrimary : c.textSecondary;
            dot    = c.textSecondary;
        }

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const double r = static_cast<double>(FromDIP(7));
        gc->SetBrush(wxBrush(bg));
        gc->SetPen(wxPen(border, m_active ? 1.25 : 1.0));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, r);

        wxFont f = LixteenMakeUiFont(m_active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL, -0.5);
        gc->SetFont(f, fg);
        double tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
        gc->GetTextExtent(m_label, &tw, &th, &td, &te);

        const double dotD = static_cast<double>(FromDIP(6));
        const double gap  = static_cast<double>(FromDIP(5));
        const double totW = dotD + gap + tw;
        const double sx   = std::max<double>(FromDIP(4), (sz.x - totW) * 0.5);

        gc->SetBrush(wxBrush(dot));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawEllipse(sx, (sz.y - dotD) * 0.5, dotD, dotD);
        gc->DrawText(m_label, sx + dotD + gap, (sz.y - th) * 0.5);
    }

    wxString              m_label;
    Tone                  m_tone;
    bool                  m_dark   = true;
    bool                  m_active = false;
    bool                  m_hover  = false;
    std::function<void()> m_onClick;
};

struct PcbPinVerifyRow
{
    std::string number;
    std::string name;
    std::string type;
    std::string net;
};

/// Zero-HWND virtual pin verification list (replaces 4*N child HWNDs for 100-500 pin ICs).
class PcbPinVerifyVList final : public wxVListBox
{
public:
    explicit PcbPinVerifyVList(wxWindow* aParent)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition,
                     aParent->FromDIP(wxSize(-1, 132)), wxNO_BORDER | wxVSCROLL)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetCursor(wxCursor(wxCURSOR_HAND));
        SetMinSize(FromDIP(wxSize(0, 96)));
        SetMaxSize(FromDIP(wxSize(-1, 152)));
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt) {
            const int hit = VirtualHitTest(aEvt.GetPosition().y);
            if (hit != wxNOT_FOUND && hit >= 0 && hit < static_cast<int>(m_rows.size()))
            {
                const std::string pnum = m_rows[static_cast<size_t>(hit)].number;
                m_selectedPinNum = (m_selectedPinNum == pnum) ? std::string() : pnum;
                Refresh(false);
                if (m_onPinClick) m_onPinClick(m_selectedPinNum);
            }
            aEvt.Skip();
        });
    }

    void SetOnPinClick(std::function<void(const std::string&)> aCb) { m_onPinClick = std::move(aCb); }

    void SetRows(std::vector<PcbPinVerifyRow> aRows, const std::string& aSelectedPin, const wxString& aEmptyHint)
    {
        m_rows           = std::move(aRows);
        m_selectedPinNum = aSelectedPin;
        m_emptyHint      = aEmptyHint;
        SetItemCount(m_rows.empty() ? 1u : m_rows.size());
        Refresh(false);
    }

    void SetSelectedPin(const std::string& aPinNum)
    {
        if (m_selectedPinNum != aPinNum)
        {
            m_selectedPinNum = aPinNum;
            Refresh(false);
        }
    }

    void ApplyThemeColors()
    {
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        SetBackgroundColour(c.cardBg);
        Refresh(false);
    }

protected:
    wxCoord OnMeasureItem(size_t) const override
    {
        return FromDIP(LixteenScaleUiDip(24));
    }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override
    {
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        wxColour bg = c.cardBg;
        if (!m_rows.empty() && aN < m_rows.size())
        {
            const bool isSel = (!m_selectedPinNum.empty() && m_selectedPinNum == m_rows[aN].number);
            bg = isSel ? c.softBlueBg : ((aN % 2 == 0) ? c.cardBg : c.inputBg);
        }
        aDc.SetBrush(wxBrush(bg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRectangle(aRect);
    }

    void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override
    {
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        aDc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        if (m_rows.empty())
        {
            aDc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
            aDc.SetTextForeground(c.textSecondary);
            int tw = 0, th = 0;
            aDc.GetTextExtent(m_emptyHint, &tw, &th);
            aDc.DrawText(m_emptyHint, aRect.x + FromDIP(4), aRect.y + (aRect.height - th) / 2);
            return;
        }
        if (aN >= m_rows.size()) return;
        const auto& row   = m_rows[aN];
        const bool  isSel = (!m_selectedPinNum.empty() && m_selectedPinNum == row.number);
        const int   padX  = FromDIP(4);
        const int   numW  = FromDIP(30);
        const int   avail = std::max(20, aRect.width - padX * 2 - numW - FromDIP(8));
        const int   nameW = avail / 2;
        const int   netW  = avail - nameW;

        const wxFont boldF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.2);
        const wxFont normF = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.2);

        auto drawCol = [&](const std::string& aTxt, int aX, int aW, const wxColour& aFg,
                           const wxFont& aFont, bool aRightAlign) {
            const wxString raw = wxString::FromUTF8(aTxt.empty() ? "-" : aTxt);
            aDc.SetFont(aFont);
            aDc.SetTextForeground(aFg);
            const wxString fit = wxControl::Ellipsize(raw, aDc, wxELLIPSIZE_END, std::max(8, aW));
            int tw = 0, th = 0;
            aDc.GetTextExtent(fit, &tw, &th);
            const int dx = aRightAlign ? std::max(aX, aX + aW - tw) : aX;
            aDc.DrawText(fit, dx, aRect.y + (aRect.height - th) / 2);
        };

        drawCol(row.number, aRect.x + padX, numW, isSel ? c.softBlueFg : c.textPrimary, boldF, false);
        drawCol(row.name, aRect.x + padX + numW + FromDIP(4), nameW,
                isSel ? c.softBlueFg : c.textPrimary, isSel ? boldF : normF, false);
        drawCol(row.net, aRect.x + padX + numW + FromDIP(8) + nameW, netW,
                row.net.empty() ? c.textSecondary : c.softBlueFg,
                row.net.empty() ? normF : boldF, true);
    }

private:
    std::vector<PcbPinVerifyRow>             m_rows;
    std::string                              m_selectedPinNum;
    wxString                                 m_emptyHint;
    std::function<void(const std::string&)>  m_onPinClick;
};

class ComponentInspectorPanelImpl final : public LIXTEEN_COMPONENT_INSPECTOR_PANEL
{
public:
    ComponentInspectorPanelImpl(wxWindow*                 aParent,
                                LIXTEEN_WORKBENCH_HOST*   aHost,
                                KIWAY_PLAYER*             aOwnerPlayer,
                                std::function<void(bool)> aOnWantNativeMode)
        : LIXTEEN_COMPONENT_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
        , m_isPcb(aOwnerPlayer && aOwnerPlayer->GetFrameType() == FRAME_PCB_EDITOR)
        , m_onWantNativeMode(std::move(aOnWantNativeMode))
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        // 1. Minimal Sequoia Inline Header: Bold "PCB · U1" / "原理图 · U12" + inline soft-blue pill "SMD · 24P"
        m_header = new SequoiaInspectorHeader(this, m_isPcb ? "PCB" : "原理图", m_isPcb ? "SMD" : "标准器件");
        root->Add(m_header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        // 2. Compact Return Bar (hidden in primary streamlined mode; visible only in Params / Pins / Native sub-views)
        m_returnBar = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* retSz = new wxBoxSizer(wxHORIZONTAL);
        m_returnBtn = new MacToolbarButton(m_returnBar, wxID_ANY, wxString::FromUTF8("← 返回精简属性"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_returnBtn->SetMinHeightDip(24);
        m_returnBtn->SetFlexibleWidth(false);
        m_returnBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(0); });
        retSz->Add(m_returnBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_subViewLbl = new wxStaticText(m_returnBar, wxID_ANY, wxEmptyString,
                                        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_subViewLbl->SetMinSize(wxSize(0, -1));
        m_subViewLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        retSz->Add(m_subViewLbl, 1, wxALIGN_CENTER_VERTICAL);
        m_returnBar->SetSizer(retSz);
        m_returnBar->Hide();
        root->Add(m_returnBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        // 3. Vertical-Only Clamped Scrollable Form Container (ZERO horizontal clipping!)
        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        SetupSequoiaVerticalScroll(m_scroll);
        auto* scrollSz = new wxBoxSizer(wxVERTICAL);

        if (m_isPcb) buildPcbSections(scrollSz);
        else buildSchematicSections(scrollSz);

        m_scroll->SetSizer(scrollSz);
        root->Add(m_scroll, 1, wxEXPAND | wxTOP, FromDIP(4));

        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void SetSubTabToGeneralIfNative() override
    {
        if (m_subTabIdx != 0)
        {
            setSubView(0, false);
        }
    }

    int GetSubTabIndex() const { return m_subTabIdx; }

    void SetPreview3D(bool aEnable3D) override
    {
        if (m_fpCanvas) m_fpCanvas->SetView3D(aEnable3D);
    }

    bool FocusValueInput() override
    {
        if (!m_valInput.ctrl) return false;
        if (m_subTabIdx != 0)
        {
            setSubView(0);
        }
        if (m_scroll) m_scroll->Scroll(0, 0);
        m_valInput.ctrl->SetFocus();
        m_valInput.ctrl->SelectAll();
        wxWeakRef<wxTextCtrl> ctrlRef(m_valInput.ctrl);
        CallAfter([ctrlRef]() {
            if (auto* tc = ctrlRef.get(); tc && !tc->IsBeingDeleted())
            {
                if (wxWindow::FindFocus() != tc)
                {
                    tc->SetFocus();
                }
                tc->SelectAll();
            }
        });
        return true;
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.is_object() || !aState.value("is_single_component", false)) return;
        m_syncing  = true;
        m_state    = aState;
        m_imperial = (aState.value("unit_system", std::string("mm")) == "mil");

        const std::string ref   = aState.value("ref", std::string());
        const std::string val   = aState.value("value", std::string());
        const std::string fp    = aState.value("footprint", std::string());
        const std::string desc  = aState.value("description", std::string());
        const std::string libId = aState.value("lib_id", std::string());

        // Header title & inline soft-blue pill
        if (m_header)
        {
            std::string title = m_isPcb ? "PCB" : "原理图";
            if (!ref.empty()) title += " · " + ref;

            std::string badge;
            const bool isDnpHdr = aState.value("dnp", false) || lixteen::pcb::IsComponentValueMarkedNc(val);
            if (m_isPcb)
            {
                const std::string mt = aState.value("mount_type", std::string("SMD"));
                const int         pc = aState.value("pad_count", 0);
                badge = (pc > 0) ? (mt + " · " + std::to_string(pc) + "P") : mt;
                if (isDnpHdr) badge = "NC · " + badge;
            }
            else
            {
                const int         pinCount = (aState.contains("pins") && aState["pins"].is_array())
                                                 ? static_cast<int>(aState["pins"].size())
                                                 : aState.value("pad_count", 0);
                const std::string fam      = ExtractPackageFamilyTag(ShortFootprintDisplay(fp));
                const int         u        = aState.value("unit", 1);
                const int         uc       = std::max(1, aState.value("unit_count", 1));
                if (!fam.empty() && pinCount > 0)
                    badge = fam + " · " + std::to_string(pinCount) + "P";
                else if (!fam.empty())
                    badge = fam;
                else if (pinCount > 0)
                    badge = std::to_string(pinCount) + "P";
                else if (uc > 1)
                    badge = "单元 " + std::to_string(u) + "/" + std::to_string(uc);
                else
                    badge = "标准器件";
                if (isDnpHdr) badge = "NC · " + badge;
            }
            m_header->SetTitleAndBadge(title, badge);
        }

        auto setTextSafe = [](wxTextCtrl* aCtrl, const std::string& aVal) {
            if (!aCtrl) return;
            if (wxWindow::FindFocus() == aCtrl) return;
            const wxString wv = wxString::FromUTF8(aVal);
            if (aCtrl->GetValue() != wv) aCtrl->ChangeValue(wv);
        };

        // Coordinates & rotation
        const std::string unitTag = m_imperial ? "mil" : "mm";
        SetStaticTextIfChanged(m_unitLbl, wxString::FromUTF8("坐标 " + unitTag));
        setTextSafe(m_xInput.ctrl, FormatCoordForUnit(aState.value("x_mm", 0.0), m_imperial));
        setTextSafe(m_yInput.ctrl, FormatCoordForUnit(aState.value("y_mm", 0.0), m_imperial));

        const double rotDeg = aState.value("rotation_deg", 0.0);
        if (m_rotInput.ctrl)
        {
            char rb[32]{};
            std::snprintf(rb, sizeof(rb), "%.1f", rotDeg);
            std::string rs(rb);
            if (rs.size() > 2 && rs.substr(rs.size() - 2) == ".0") rs.resize(rs.size() - 2);
            if (rs == "-0") rs = "0";
            setTextSafe(m_rotInput.ctrl, rs + "°");
        }
        if (m_schRotSeg)
        {
            const int d = ((static_cast<int>(std::lround(rotDeg)) % 360) + 360) % 360;
            int idx = 0;
            if (d >= 45 && d < 135) idx = 1;
            else if (d >= 135 && d < 225) idx = 2;
            else if (d >= 225 && d < 315) idx = 3;
            m_schRotSeg->SetSelectedIndex(idx);
        }
        if (m_schMirrorBtn)
        {
            const bool mir = aState.value("mirror_x", false);
            m_schMirrorBtn->SetStatusDot(true, mir);
            m_schMirrorBtn->SetActive(mir);
        }

        // Common fields
        setTextSafe(m_refInput.ctrl, ref);
        if (m_refEye) m_refEye->SetActive(aState.value("ref_visible", true));
        setTextSafe(m_valInput.ctrl, val);
        if (m_valEye) m_valEye->SetActive(aState.value("value_visible", true));
        setTextSafe(m_descInput.ctrl, desc);
        SyncMultilineInputHeight(m_descInput);

        const bool effDnp    = aState.value("dnp", false) || lixteen::pcb::IsComponentValueMarkedNc(val);
        const bool dnpFromNc = aState.value("dnp_from_nc", false) || lixteen::pcb::IsComponentValueMarkedNc(val);
        if (m_mountNormalBtn) m_mountNormalBtn->SetActive(!effDnp);
        if (m_mountDnpBtn) m_mountDnpBtn->SetActive(effDnp);
        if (m_dnpHintLbl)
        {
            const SequoiaInspectorColors c = GetSequoiaInspectorColors();
            if (effDnp)
            {
                const wxColour fg = m_dark ? wxColour(252, 165, 165) : wxColour(185, 28, 28);
                SetStaticTextIfChanged(m_dnpHintLbl, wxString::FromUTF8(
                    dnpFromNc ? "已识别原理图 NC · 不计入 BOM 且 3D 仅留焊盘"
                              : "不贴装 (NC) · 已同步原理图，排除 BOM 且 3D 仅留焊盘"), &fg);
            }
            else
            {
                SetStaticTextIfChanged(m_dnpHintLbl, wxString::FromUTF8("正常贴装 · 计入 BOM 与 3D 完整模型"),
                                       &c.textSecondary);
            }
        }

        // PCB-specific fields
        if (m_isPcb)
        {
            const std::string layer = aState.value("layer", std::string("F.Cu"));
            if (m_layerSeg) m_layerSeg->SetSelectedIndex(layer == "B.Cu" ? 1 : 0);

            const bool isLocked = aState.value("locked", false);
            if (m_pcbLockIcon) m_pcbLockIcon->SetActive(isLocked);
            if (m_xInput.ctrl && m_xInput.ctrl->IsEnabled() != !isLocked) m_xInput.ctrl->Enable(!isLocked);
            if (m_yInput.ctrl && m_yInput.ctrl->IsEnabled() != !isLocked) m_yInput.ctrl->Enable(!isLocked);

            if (m_areaLbl)
            {
                char ab[96]{};
                std::snprintf(ab, sizeof(ab), "%.2f mm²  ·  %d 个焊盘",
                              aState.value("area_mm2", 0.0), aState.value("pad_count", 0));
                SetStaticTextIfChanged(m_areaLbl, wxString::FromUTF8(ab));
            }

            const std::string fpNameOnly = aState.value("footprint_name", ShortFootprintDisplay(fp));
            const std::string fpLibOnly  = aState.value("footprint_lib", std::string());
            if (m_fpInput.ctrl)
            {
                setTextSafe(m_fpInput.ctrl, fpNameOnly.empty() ? "-" : fpNameOnly);
                const wxString tip = wxString::FromUTF8(
                    "封装: " + (fpNameOnly.empty() ? "-" : fpNameOnly) +
                    "\n所属库: " + (fpLibOnly.empty() ? "工程内嵌封装" : fpLibOnly));
                m_fpInput.ctrl->SetToolTip(tip);
                if (m_fpInput.shell) m_fpInput.shell->SetToolTip(tip);
            }
            SetStaticTextIfChanged(m_fpLibLbl, wxString::FromUTF8(fpLibOnly.empty() ? "工程内嵌封装" : fpLibOnly));
            if (m_schLinkLbl)
            {
                const std::string sp = aState.value("sheet_path", std::string());
                SetStaticTextIfChanged(m_schLinkLbl, wxString::FromUTF8("位号 " + ref + (sp.empty() ? "" : (" · " + sp))));
            }
        }
        else
        {
            if (m_schUnitLbl)
            {
                const int u  = aState.value("unit", 1);
                const int uc = std::max(1, aState.value("unit_count", 1));
                SetStaticTextIfChanged(m_schUnitLbl, wxString::FromUTF8("第 " + std::to_string(u) + " 单元 / 共 " + std::to_string(uc) + " 单元"));
            }
            SetStaticTextIfChanged(m_schLibLbl, wxString::FromUTF8(libId.empty() ? "-" : libId));
            if (m_schNoSimBtn)
            {
                const bool v = aState.value("exclude_from_sim", false);
                m_schNoSimBtn->SetStatusDot(true, v);
                m_schNoSimBtn->SetActive(v);
            }

            const std::string fpShort = ShortFootprintDisplay(fp);
            if (m_fpInput.ctrl)
            {
                setTextSafe(m_fpInput.ctrl, fpShort.empty() ? "未绑定封装" : fpShort);
                const wxString tip = wxString::FromUTF8(fp.empty() ? "未绑定封装（点击右侧「更换」选择）" : ("完整封装: " + fp));
                m_fpInput.ctrl->SetToolTip(tip);
                if (m_fpInput.shell) m_fpInput.shell->SetToolTip(tip);
            }
            if (m_fpEye) m_fpEye->SetActive(aState.value("footprint_visible", false));
        }

        bool multiUnitLayoutDirty = false;
        if (!m_isPcb)
        {
            multiUnitLayoutDirty = syncSchematicMultiUnitControls(aState);
        }

        // PCB mode: Live Schematic Symbol Preview + Pinout Verification; Schematic mode: Footprint Preview
        if (m_isPcb)
        {
            updatePcbSymbolPreviewAndPins(aState, ref, val, fp, effDnp);
        }
        else
        {
            updateEmbeddedFootprintPreview(aState, fp, aState.value("part_id", std::string()), ref, val, libId);
        }

        bool layoutChanged = multiUnitLayoutDirty;
        const bool isParamsTab = m_isPcb ? (m_subTabIdx == 1) : (m_subTabIdx == 3);
        const bool isPinsTab   = (!m_isPcb && m_subTabIdx == 1);

        // Sync inline Common Component Attributes (Voltage, Tolerance, Manufacturer, MPN, LCSC)
        const nlohmann::json fields = aState.contains("fields") && aState["fields"].is_array()
                                          ? aState["fields"]
                                          : nlohmann::json::array();
        syncInlineCommonAttributes(fields);

        // Rebuild dynamic Parameters rows lazily (only immediately when Parameters sub-tab is active)
        const std::string fieldsSig = fields.dump() + "|" + std::to_string(m_paramFilterMode);
        if (fieldsSig != m_lastFieldsSig)
        {
            m_pendingFields      = fields;
            m_pendingFieldsSig   = fieldsSig;
            m_pendingFieldsDirty = true;
            if (isParamsTab)
            {
                m_lastFieldsSig      = fieldsSig;
                m_pendingFieldsDirty = false;
                rebuildParametersList(fields);
                layoutChanged = true;
            }
        }

        // Rebuild schematic Pins table lazily (only immediately when Pins sub-tab is active)
        if (!m_isPcb && m_pinsPanel)
        {
            const nlohmann::json pins = aState.contains("pins") && aState["pins"].is_array()
                                            ? aState["pins"]
                                            : nlohmann::json::array();
            const std::string pinsSig = pins.dump();
            if (pinsSig != m_lastPinsSig)
            {
                m_pendingPins      = pins;
                m_pendingPinsSig   = pinsSig;
                m_pendingPinsDirty = true;
                if (isPinsTab)
                {
                    m_lastPinsSig      = pinsSig;
                    m_pendingPinsDirty = false;
                    rebuildPinsTable(pins);
                    layoutChanged = true;
                }
            }
        }

        m_syncing = false;
        if (layoutChanged)
        {
            RefreshSequoiaVerticalScroll(m_scroll);
        }
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        SetBackgroundColour(c.chromeBg);

        if (m_header) m_header->ApplyTheme(aDark);
        if (m_returnBar) m_returnBar->SetBackgroundColour(c.chromeBg);
        if (m_returnBtn)
        {
            m_returnBtn->SetBackgroundColour(c.chromeBg);
            m_returnBtn->ApplyTheme(aDark);
        }
        if (m_subViewLbl)
        {
            m_subViewLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
            m_subViewLbl->SetBackgroundColour(c.chromeBg);
            m_subViewLbl->SetForegroundColour(c.textSecondary);
        }
        if (m_scroll) m_scroll->SetBackgroundColour(c.chromeBg);
        if (m_generalPanel) m_generalPanel->SetBackgroundColour(c.chromeBg);
        if (m_paramsTabPanel) m_paramsTabPanel->SetBackgroundColour(c.chromeBg);
        if (m_pinsTabPanel) m_pinsTabPanel->SetBackgroundColour(c.chromeBg);

        for (auto* sec : m_secHeaders) if (sec) sec->ApplyTheme(aDark);
        for (auto* card : m_sectionCards) if (card) card->SetCardColours(c.cardBg, c.cardBorder);

        for (const auto& entry : m_formLabels)
        {
            RefreshSequoiaFormLabelFont(entry.first, c.cardBg, c.textSecondary, entry.second);
        }
        for (auto* lbl : m_valueLabels)
        {
            if (lbl)
            {
                lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
                lbl->SetBackgroundColour(c.cardBg);
                lbl->SetForegroundColour(c.textPrimary);
            }
        }
        for (auto& inp : m_allInputs)
        {
            ApplyRoundedInputTheme(inp, aDark);
        }
        for (auto* ico : m_iconToggles) if (ico) ico->ApplyTheme(aDark);
        for (auto* seg : m_innerSegs)
        {
            if (seg)
            {
                seg->SetBackgroundColour(c.cardBg);
                seg->ApplyTheme(aDark);
            }
        }
        for (auto* btn : m_innerBtns)
        {
            if (btn)
            {
                btn->SetBackgroundColour(c.cardBg);
                btn->ApplyTheme(aDark);
            }
        }
        if (m_fpCanvas) m_fpCanvas->ApplyTheme(aDark);
        if (m_symCanvas) m_symCanvas->ApplyTheme(aDark);
        if (m_mountNormalBtn) m_mountNormalBtn->ApplyTheme(aDark);
        if (m_mountDnpBtn) m_mountDnpBtn->ApplyTheme(aDark);
        if (m_dnpHintLbl) m_dnpHintLbl->SetBackgroundColour(c.cardBg);
        if (m_pcbSymTitleLbl)
        {
            m_pcbSymTitleLbl->SetBackgroundColour(c.cardBg);
            m_pcbSymTitleLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_pcbSymUnitLbl)
        {
            m_pcbSymUnitLbl->SetBackgroundColour(c.cardBg);
            m_pcbSymUnitLbl->SetForegroundColour(c.softBlueFg);
        }
        if (m_pcbPinHdrPanel) m_pcbPinHdrPanel->SetBackgroundColour(c.cardBg);
        if (m_pcbPinVList) m_pcbPinVList->ApplyThemeColors();
        if (m_schFpBlock) m_schFpBlock->SetBackgroundColour(c.cardBg);
        if (m_multiUnitPanel) m_multiUnitPanel->SetBackgroundColour(c.cardBg);
        if (m_unitCapsulesPanel) m_unitCapsulesPanel->SetBackgroundColour(c.cardBg);
        applyMissingUnitAlertTheme();
        if (m_paramsContainer) m_paramsContainer->SetBackgroundColour(c.cardBg);
        if (m_pinsPanel) m_pinsPanel->SetBackgroundColour(c.cardBg);

        m_lastFieldsSig.clear();
        m_lastPinsSig.clear();
        m_lastSymPreviewSig.clear();
        m_lastMultiUnitSig.clear();
        if (m_state.is_object() && m_state.value("is_single_component", false))
        {
            UpdateFromStateJson(m_state);
        }
        else
        {
            RefreshSequoiaVerticalScroll(m_scroll);
            Layout();
        }
        Refresh(false);
    }

private:
    MacCardPanel* addPlainCard(wxWindow* aParent, wxBoxSizer* aTargetSz, int aTopMarginDip = 6)
    {
        auto* card = new MacCardPanel(aParent, 10);
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        card->SetCardColours(c.cardBg, c.cardBorder);
        aTargetSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(aTopMarginDip));
        m_sectionCards.push_back(card);
        return card;
    }

    MacCardPanel* addCollapsibleSection(wxWindow*          aParent,
                                        wxBoxSizer*        aTargetSz,
                                        const std::string& aTitle,
                                        bool               aDefaultExpanded = false)
    {
        auto* card = new MacCardPanel(aParent, 10);
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        card->SetCardColours(c.cardBg, c.cardBorder);

        auto* hdr = new InspectorSectionHeader(
            aParent, aTitle, m_dark, aDefaultExpanded,
            [this, card](bool aExp) {
                ToggleInspectorSectionSmooth(m_scroll, this, card, aExp);
            });
        aTargetSz->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
        aTargetSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));
        card->Show(aDefaultExpanded);
        m_secHeaders.push_back(hdr);
        m_sectionCards.push_back(card);
        return card;
    }

    wxStaticText* makeFormLabel(wxWindow* aParent, const std::string& aText, int aWidthDip = 52)
    {
        auto* st = MakeSequoiaFormLabel(aParent, aText, aWidthDip);
        m_formLabels.emplace_back(st, aWidthDip);
        return st;
    }

    wxStaticText* makeValLabel(wxWindow* aParent, const std::string& aText)
    {
        auto* st = new wxStaticText(aParent, wxID_ANY, wxString::FromUTF8(aText),
                                    wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
        st->SetMinSize(wxSize(0, -1));
        m_valueLabels.push_back(st);
        return st;
    }

    void setSubView(int aViewIdx, bool aNotifyNative = true)
    {
        m_subTabIdx = aViewIdx;
        syncSubTabVisibility();
        if (aNotifyNative && m_onWantNativeMode)
        {
            m_onWantNativeMode(m_subTabIdx == 2);
        }
    }

    void commitPatch(const nlohmann::json& aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        lixteen::library::PartsDatabase::SetGlobalActiveInstance(&m_host->GetPartsDatabase());
        std::string err;
        if (m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err))
        {
            // Force field signature invalidation when Value or Footprint changed so reconciled LCSC/MPN refreshes immediately
            if (!m_isPcb && (aPatch.contains("value") || aPatch.contains("footprint") || aPatch.contains("text")))
            {
                m_lastFieldsSig.clear();
            }
            nlohmann::json st;
            if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
            {
                UpdateFromStateJson(st);
            }
        }
    }

    void commitPositionInputs()
    {
        if (m_syncing) return;
        double xVal = 0.0, yVal = 0.0;
        if (!ParseDoubleFlexible(SafeUtf8(m_xInput.ctrl->GetValue()), xVal) ||
            !ParseDoubleFlexible(SafeUtf8(m_yInput.ctrl->GetValue()), yVal))
            return;
        const double xMm = m_imperial ? (xVal * 0.0254) : xVal;
        const double yMm = m_imperial ? (yVal * 0.0254) : yVal;
        if (std::abs(xMm - m_state.value("x_mm", 0.0)) < 1e-4 &&
            std::abs(yMm - m_state.value("y_mm", 0.0)) < 1e-4)
            return;
        commitPatch({{"x_mm", xMm}, {"y_mm", yMm}});
    }

    void addPositionRows(wxWindow* locCard, wxBoxSizer* locSz)
    {
        for (auto* shell : {m_xInput.shell, m_yInput.shell})
        {
            auto* axis = new wxBoxSizer(wxHORIZONTAL);
            axis->Add(makeFormLabel(locCard, shell == m_xInput.shell ? "X" : "Y", 22),
                      0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            axis->Add(shell, 1, wxALIGN_CENTER_VERTICAL);
            locSz->Add(axis, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
        }
    }

    void buildPcbSections(wxBoxSizer* aScrollSz)
    {
        m_generalPanel = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        auto* genSz    = new wxBoxSizer(wxVERTICAL);

        // ---- Card 1: Core Identity (Reference / Value / Footprint) — matches Apple Sequoia ref ----
        auto* idCard = addPlainCard(m_generalPanel, genSz, 6);
        auto* idSz   = new wxBoxSizer(wxVERTICAL);

        // 位号 + Eye
        auto* refRow = new wxBoxSizer(wxHORIZONTAL);
        refRow->Add(makeFormLabel(idCard, "位号", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_refInput = MakeRoundedInput(idCard, m_dark, "U1", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_refInput.ctrl->GetValue()));
            if (!v.empty() && v != m_state.value("ref", std::string())) commitPatch({{"ref", v}});
        }, 40);
        m_allInputs.push_back(m_refInput);
        refRow->Add(m_refInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_refEye = new MiniVectorToggleIcon(idCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "显示 / 隐藏位号丝印",
                                            [this](bool aVis) { commitPatch({{"ref_visible", aVis}}); });
        m_iconToggles.push_back(m_refEye);
        refRow->Add(m_refEye, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(refRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 数值 + Eye
        auto* valRow = new wxBoxSizer(wxHORIZONTAL);
        valRow->Add(makeFormLabel(idCard, "数值", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_valInput = MakeRoundedInput(idCard, m_dark, "10k", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
            if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
        }, 40);
        m_allInputs.push_back(m_valInput);
        valRow->Add(m_valInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_valEye = new MiniVectorToggleIcon(idCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "显示 / 隐藏参数值文字",
                                            [this](bool aVis) { commitPatch({{"value_visible", aVis}}); });
        m_iconToggles.push_back(m_valEye);
        valRow->Add(m_valEye, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(valRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 封装 + [更换] pill
        auto* fpRow = new wxBoxSizer(wxHORIZONTAL);
        fpRow->Add(makeFormLabel(idCard, "封装", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_fpInput = MakeRoundedInput(idCard, m_dark, "-", nullptr, 40, false, false, true);
        m_allInputs.push_back(m_fpInput);
        fpRow->Add(m_fpInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* swapFpBtn = new MacToolbarButton(idCard, wxID_ANY, wxString::FromUTF8("更换"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        swapFpBtn->SetMinHeightDip(26);
        swapFpBtn->SetFlexibleWidth(false);
        swapFpBtn->SetToolTip(wxString::FromUTF8("按当前器件类型筛选并更换 PCB 封装"));
        swapFpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptSwapPcbFootprint(); });
        m_innerBtns.push_back(swapFpBtn);
        fpRow->Add(swapFpBtn, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(fpRow, 0, wxEXPAND);

        auto* idOut = new wxBoxSizer(wxVERTICAL);
        idOut->Add(idSz, 1, wxEXPAND | wxALL, FromDIP(10));
        idCard->SetSizer(idOut);

        // ---- Card 2: Coordinates (+ Lock Icon), Rotation, PCB Layer & Mount State (Normal / DNP) ----
        auto* locCard = addPlainCard(m_generalPanel, genSz, 8);
        auto* locSz   = new wxBoxSizer(wxVERTICAL);

        auto* xyRow = new wxBoxSizer(wxHORIZONTAL);
        m_unitLbl   = makeFormLabel(locCard, "坐标 mm", 52);
        xyRow->Add(m_unitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_xInput = MakeRoundedInput(locCard, m_dark, "X", [this]() { commitPositionInputs(); }, 34, false, true);
        m_yInput = MakeRoundedInput(locCard, m_dark, "Y", [this]() { commitPositionInputs(); }, 34, false, true);
        m_allInputs.push_back(m_xInput);
        m_allInputs.push_back(m_yInput);
        xyRow->AddStretchSpacer();
        m_pcbLockIcon = new MiniVectorToggleIcon(
            locCard, MiniVectorToggleIcon::Kind::Lock, m_dark, false,
            "锁定 / 解锁器件位置",
            [this](bool aLocked) { commitPatch({{"locked", aLocked}}); });
        m_iconToggles.push_back(m_pcbLockIcon);
        xyRow->Add(m_pcbLockIcon, 0, wxALIGN_CENTER_VERTICAL);
        locSz->Add(xyRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        addPositionRows(locCard, locSz);

        auto* rotRow = new wxBoxSizer(wxHORIZONTAL);
        rotRow->Add(makeFormLabel(locCard, "旋转角度", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_rotInput = MakeRoundedInput(locCard, m_dark, "0°", [this]() {
            double deg = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_rotInput.ctrl->GetValue()), deg))
            {
                if (std::abs(deg - m_state.value("rotation_deg", 0.0)) > 1e-3)
                    commitPatch({{"rotation_deg", deg}});
            }
        }, 36, false, true);
        m_allInputs.push_back(m_rotInput);
        rotRow->Add(m_rotInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* rot90Btn = new MacToolbarButton(locCard, wxID_ANY, wxString::FromUTF8("+90°"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        rot90Btn->SetMinHeightDip(26);
        rot90Btn->SetFlexibleWidth(false);
        rot90Btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const double cur = m_state.value("rotation_deg", 0.0);
            commitPatch({{"rotation_deg", std::fmod(cur + 90.0, 360.0)}});
        });
        m_innerBtns.push_back(rot90Btn);
        rotRow->Add(rot90Btn, 0, wxALIGN_CENTER_VERTICAL);
        locSz->Add(rotRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* layRow = new wxBoxSizer(wxHORIZONTAL);
        layRow->Add(makeFormLabel(locCard, "所在层", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_layerSeg = new MacSegmentedControl(locCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("顶层 Top"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("底层 Bot"), wxEmptyString},
        });
        m_layerSeg->SetUseParentBg(true);
        m_layerSeg->SetSegmentMetricsDip(46, 24);
        m_layerSeg->SetFlexibleWidth(true, 92);
        m_layerSeg->SetOnChanged([this](int aIdx) {
            commitPatch({{"layer", aIdx == 1 ? "B.Cu" : "F.Cu"}});
        });
        m_innerSegs.push_back(m_layerSeg);
        layRow->Add(m_layerSeg, 1, wxALIGN_CENTER_VERTICAL);
        locSz->Add(layRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // Mount State: Two-state colored buttons ("正常贴装" emerald green / "不贴装" crimson red)
        auto* dnpRow = new wxBoxSizer(wxHORIZONTAL);
        locSz->Add(makeFormLabel(locCard, "贴装状态", 72), 0, wxBOTTOM, FromDIP(4));
        m_mountNormalBtn = new MountStateToggleBtn(
            locCard, "正常贴装", MountStateToggleBtn::Tone::NormalGreen, m_dark, true,
            [this]() {
                const bool curDnp = m_state.value("dnp", false) ||
                                    lixteen::pcb::IsComponentValueMarkedNc(m_state.value("value", std::string()));
                if (curDnp) commitPatch({{"dnp", false}});
            });
        m_mountDnpBtn = new MountStateToggleBtn(
            locCard, "不贴装", MountStateToggleBtn::Tone::DnpRed, m_dark, false,
            [this]() {
                const bool curDnp = m_state.value("dnp", false) ||
                                    lixteen::pcb::IsComponentValueMarkedNc(m_state.value("value", std::string()));
                if (!curDnp) commitPatch({{"dnp", true}});
            });
        dnpRow->Add(m_mountNormalBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        dnpRow->Add(m_mountDnpBtn, 1, wxALIGN_CENTER_VERTICAL);
        locSz->Add(dnpRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        m_dnpHintLbl = new wxStaticText(locCard, wxID_ANY, wxString::FromUTF8("正常贴装 · 计入 BOM 与 3D 完整模型"),
                                        wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT | wxST_ELLIPSIZE_END);
        m_dnpHintLbl->SetMinSize(wxSize(0, -1));
        m_dnpHintLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
        locSz->Add(m_dnpHintLbl, 0, wxEXPAND);

        auto* locOut = new wxBoxSizer(wxVERTICAL);
        locOut->Add(locSz, 1, wxEXPAND | wxALL, FromDIP(10));
        locCard->SetSizer(locOut);

        // ---- Inline Common Attributes (Voltage / Tolerance / Manufacturer / MPN / LCSC) ----
        buildInlineCommonAttributesSection(m_generalPanel, genSz);

        // ---- Disclosure 1 (Expanded by default in PCB): Live Schematic Symbol Preview & Pinout Verification ----
        auto* symCard = addCollapsibleSection(m_generalPanel, genSz, "符号实时预览（引脚定义核对）", true);
        auto* symSz   = new wxBoxSizer(wxVERTICAL);

        auto* symTopRow = new wxBoxSizer(wxHORIZONTAL);
        m_pcbSymTitleLbl = new wxStaticText(symCard, wxID_ANY, wxString::FromUTF8("原理图符号"),
                                            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_pcbSymTitleLbl->SetMinSize(wxSize(0, -1));
        m_pcbSymTitleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        m_pcbSymUnitLbl = new wxStaticText(symCard, wxID_ANY, wxString::FromUTF8("-"),
                                           wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
        m_pcbSymUnitLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
        symTopRow->Add(m_pcbSymTitleLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        symTopRow->Add(m_pcbSymUnitLbl, 0, wxALIGN_CENTER_VERTICAL);
        symSz->Add(symTopRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        m_symCanvas = new PartSymbolPreviewCanvas(symCard, 154, m_dark, true);
        symSz->Add(m_symCanvas, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        m_pcbPinFilter = MakeRoundedInput(symCard, m_dark, "搜索引脚号 / 定义 / 网络...", nullptr, 40);
        if (m_pcbPinFilter.ctrl)
        {
            m_pcbPinFilter.ctrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { rebuildPcbPinVerifyList(); });
        }
        m_allInputs.push_back(m_pcbPinFilter);
        symSz->Add(m_pcbPinFilter.shell, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        m_pcbPinHdrPanel = new wxPanel(symCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* pinHdrSz   = new wxBoxSizer(wxHORIZONTAL);
        auto  addPinHdr  = [&](const char* t, int wDip, int prop, long align = 0) {
            auto* st = new wxStaticText(m_pcbPinHdrPanel, wxID_ANY, wxString::FromUTF8(t),
                                        wxDefaultPosition,
                                        wDip > 0 ? FromDIP(wxSize(wDip, -1)) : wxDefaultSize,
                                        align | wxST_ELLIPSIZE_END);
            if (prop > 0) st->SetMinSize(wxSize(0, -1));
            st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.5));
            pinHdrSz->Add(st, prop, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        };
        addPinHdr("脚", 30, 0);
        addPinHdr("符号定义", 0, 1);
        addPinHdr("网络", 0, 1, wxALIGN_RIGHT);
        m_pcbPinHdrPanel->SetSizer(pinHdrSz);
        symSz->Add(m_pcbPinHdrPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(3));

        m_pcbPinVList = new PcbPinVerifyVList(symCard);
        m_pcbPinVList->SetOnPinClick([this](const std::string& aPinNum) {
            m_selectedPinNum = aPinNum;
            if (m_symCanvas) m_symCanvas->SetHighlightedPinNumber(m_selectedPinNum);
        });
        symSz->Add(m_pcbPinVList, 0, wxEXPAND);

        auto* symOut = new wxBoxSizer(wxVERTICAL);
        symOut->Add(symSz, 1, wxEXPAND | wxALL, FromDIP(8));
        symCard->SetSizer(symOut);

        // ---- Disclosure 2 (Collapsed by default): Package Info, Description & Advanced ----
        auto* mfgCard = addCollapsibleSection(m_generalPanel, genSz, "封装、描述与高级（默认折叠）", false);
        auto* mSz     = new wxBoxSizer(wxVERTICAL);

        auto* fplRow = new wxBoxSizer(wxHORIZONTAL);
        fplRow->Add(makeFormLabel(mfgCard, "封装库", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_fpLibLbl = makeValLabel(mfgCard, "-");
        fplRow->Add(m_fpLibLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(fplRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* areaRow = new wxBoxSizer(wxHORIZONTAL);
        areaRow->Add(makeFormLabel(mfgCard, "占板面积", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_areaLbl = makeValLabel(mfgCard, "-");
        areaRow->Add(m_areaLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(areaRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* linkRow = new wxBoxSizer(wxHORIZONTAL);
        linkRow->Add(makeFormLabel(mfgCard, "原理图", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_schLinkLbl = makeValLabel(mfgCard, "-");
        linkRow->Add(m_schLinkLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(linkRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* descRow = new wxBoxSizer(wxHORIZONTAL);
        descRow->Add(makeFormLabel(mfgCard, "描述", 52), 0, wxALIGN_TOP | wxTOP | wxRIGHT, FromDIP(6));
        m_descInput = MakeRoundedInput(mfgCard, m_dark, "器件说明...", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_descInput.ctrl->GetValue()));
            if (v != m_state.value("description", std::string())) commitPatch({{"description", v}});
        }, 44, true);
        m_allInputs.push_back(m_descInput);
        descRow->Add(m_descInput.shell, 1, wxEXPAND);
        mSz->Add(descRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // Advanced view launchers: Custom Parameters / Native Full Properties
        auto* advBtns = new wxBoxSizer(wxHORIZONTAL);
        auto* paramBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("自定义参数"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        paramBtn->SetMinHeightDip(25);
        paramBtn->SetFlexibleWidth(true, 64);
        paramBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(1); });
        m_innerBtns.push_back(paramBtn);

        auto* nativeBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("全部原生属性"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        nativeBtn->SetMinHeightDip(25);
        nativeBtn->SetFlexibleWidth(true, 64);
        nativeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(2); });
        m_innerBtns.push_back(nativeBtn);

        advBtns->Add(paramBtn, 1, wxRIGHT, FromDIP(6));
        advBtns->Add(nativeBtn, 1);
        mSz->Add(advBtns, 0, wxEXPAND);

        auto* mOut = new wxBoxSizer(wxVERTICAL);
        mOut->Add(mSz, 1, wxEXPAND | wxALL, FromDIP(10));
        mfgCard->SetSizer(mOut);

        m_generalPanel->SetSizer(genSz);
        aScrollSz->Add(m_generalPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // ---- Secondary Sub-View 1: Parameters ----
        buildParametersSubPanel(aScrollSz);
    }

    void buildSchematicSections(wxBoxSizer* aScrollSz)
    {
        m_generalPanel = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        auto* genSz    = new wxBoxSizer(wxVERTICAL);

        // ---- Card 1: Core Identity (Reference / Value / Footprint + Swap) — matches user red-boxed ref ----
        auto* idCard = addPlainCard(m_generalPanel, genSz, 6);
        auto* idSz   = new wxBoxSizer(wxVERTICAL);

        // 位号 + Eye
        auto* refRow = new wxBoxSizer(wxHORIZONTAL);
        refRow->Add(makeFormLabel(idCard, "位号", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_refInput = MakeRoundedInput(idCard, m_dark, "U12", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_refInput.ctrl->GetValue()));
            if (!v.empty() && v != m_state.value("ref", std::string())) commitPatch({{"ref", v}});
        }, 40);
        m_allInputs.push_back(m_refInput);
        refRow->Add(m_refInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_refEye = new MiniVectorToggleIcon(idCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "显示 / 隐藏位号",
                                            [this](bool aVis) { commitPatch({{"ref_visible", aVis}}); });
        m_iconToggles.push_back(m_refEye);
        refRow->Add(m_refEye, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(refRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 数值 + Eye (Enter commits and returns focus to canvas; Escape cancels)
        auto* valRow = new wxBoxSizer(wxHORIZONTAL);
        valRow->Add(makeFormLabel(idCard, "数值", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_valInput = MakeRoundedInput(idCard, m_dark, "10k / 22uF 25V", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
            if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
        }, 40);
        if (m_valInput.ctrl)
        {
            m_valInput.ctrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
                const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
                if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
                if (m_ownerPlayer)
                {
                    if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
                }
            });
            m_valInput.ctrl->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
                if (aEvt.GetKeyCode() == WXK_ESCAPE)
                {
                    m_valInput.ctrl->ChangeValue(wxString::FromUTF8(m_state.value("value", std::string())));
                    if (m_ownerPlayer)
                    {
                        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
                    }
                    return;
                }
                aEvt.Skip();
            });
        }
        m_allInputs.push_back(m_valInput);
        valRow->Add(m_valInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_valEye = new MiniVectorToggleIcon(idCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "显示 / 隐藏数值",
                                            [this](bool aVis) { commitPatch({{"value_visible", aVis}}); });
        m_iconToggles.push_back(m_valEye);
        valRow->Add(m_valEye, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(valRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 封装 + [更换] pill
        auto* fpRow = new wxBoxSizer(wxHORIZONTAL);
        fpRow->Add(makeFormLabel(idCard, "封装", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_fpInput = MakeRoundedInput(idCard, m_dark, "未绑定封装", nullptr, 40, false, false, true);
        m_allInputs.push_back(m_fpInput);
        fpRow->Add(m_fpInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* swapBtn = new MacToolbarButton(idCard, wxID_ANY, wxString::FromUTF8("更换"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        swapBtn->SetMinHeightDip(26);
        swapBtn->SetFlexibleWidth(false);
        swapBtn->SetToolTip(wxString::FromUTF8("仅筛选当前器件类型的匹配封装（如电容仅显示 C_0201 / C_0402）"));
        swapBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptSwapSchematicFootprint(); });
        m_innerBtns.push_back(swapBtn);
        fpRow->Add(swapBtn, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(fpRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // Multi-Unit Quick-Switch Capsule Row (Unit A / B / C...) + Unplaced Power-Unit Amber Alert
        m_multiUnitPanel = new wxPanel(idCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* muSz       = new wxBoxSizer(wxVERTICAL);

        auto* muSwitchRow = new wxBoxSizer(wxHORIZONTAL);
        muSwitchRow->Add(makeFormLabel(m_multiUnitPanel, "单元", 50), 0, wxALIGN_TOP | wxTOP | wxRIGHT, FromDIP(4));
        m_unitCapsulesPanel = new wxPanel(m_multiUnitPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_unitCapsulesSizer = new wxWrapSizer(wxHORIZONTAL);
        m_unitCapsulesPanel->SetSizer(m_unitCapsulesSizer);
        muSwitchRow->Add(m_unitCapsulesPanel, 1, wxEXPAND);
        muSz->Add(muSwitchRow, 0, wxEXPAND);

        m_missingUnitAlertCard = new MacCardPanel(m_multiUnitPanel, 8);
        auto* alertOut         = new wxBoxSizer(wxVERTICAL);
        auto* alertRow         = new wxBoxSizer(wxHORIZONTAL);
        m_missingUnitAlertLbl  = new wxStaticText(
            m_missingUnitAlertCard, wxID_ANY,
            wxString::FromUTF8("⚠ 尚有未放置单元 (如供电单元 Unit C)"),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_missingUnitAlertLbl->SetMinSize(wxSize(0, -1));
        m_missingUnitAlertLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
        alertRow->Add(m_missingUnitAlertLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_placeMissingUnitBtn = new MacToolbarButton(
            m_missingUnitAlertCard, wxID_ANY, wxString::FromUTF8("放置缺失单元"),
            MacIconId::PlaceComponent, MacButtonVariant::TintedAccent);
        m_placeMissingUnitBtn->SetMinHeightDip(24);
        m_placeMissingUnitBtn->SetFlexibleWidth(false);
        m_placeMissingUnitBtn->SetToolTip(wxString::FromUTF8("一键在原理图画布交互放置当前器件尚未放置的供电或逻辑子单元"));
        m_placeMissingUnitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { triggerPlaceMissingUnit(); });
        alertRow->Add(m_placeMissingUnitBtn, 0, wxALIGN_CENTER_VERTICAL);
        alertOut->Add(alertRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(7));
        m_missingUnitAlertCard->SetSizer(alertOut);
        m_missingUnitAlertCard->Hide();
        muSz->Add(m_missingUnitAlertCard, 0, wxEXPAND | wxTOP, FromDIP(6));

        m_multiUnitPanel->SetSizer(muSz);
        m_multiUnitPanel->Hide();
        idSz->Add(m_multiUnitPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 1-Click Symmetric Ref/Value Alignment ("C1 || 4.7uF" / "R1 /\/\/ 100R")
        auto* tidyRow = new wxBoxSizer(wxHORIZONTAL);
        tidyRow->Add(makeFormLabel(idCard, "排版", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        auto* tidyFieldsBtn = new MacToolbarButton(
            idCard, wxID_ANY, wxString::FromUTF8("对称对齐位号/值 (C1 || 4.7uF)"),
            MacIconId::AlignCenterH, MacButtonVariant::Capsule);
        tidyFieldsBtn->SetMinHeightDip(25);
        tidyFieldsBtn->SetFlexibleWidth(true, 96);
        tidyFieldsBtn->SetToolTip(wxString::FromUTF8(
            "一键将位号与数值对称对齐至左右引脚上方同一水平基线，并自动避让导线与相邻器件 (Alt+T)"));
        tidyFieldsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_valInput.ctrl)
            {
                const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
                if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
            }
            commitPatch({{"trigger_auto_tidy_fields", true}});
        });
        m_innerBtns.push_back(tidyFieldsBtn);
        tidyRow->Add(tidyFieldsBtn, 1, wxALIGN_CENTER_VERTICAL);
        idSz->Add(tidyRow, 0, wxEXPAND);

        auto* idOut = new wxBoxSizer(wxVERTICAL);
        idOut->Add(idSz, 1, wxEXPAND | wxALL, FromDIP(10));
        idCard->SetSizer(idOut);

        // ---- Card 2: Coordinates & Rotation (Right-aligned X/Y + 0° + [+90°]) ----
        auto* locCard = addPlainCard(m_generalPanel, genSz, 8);
        auto* locSz   = new wxBoxSizer(wxVERTICAL);

        auto* xyRow = new wxBoxSizer(wxHORIZONTAL);
        m_unitLbl   = makeFormLabel(locCard, "坐标 mm", 52);
        xyRow->Add(m_unitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_xInput = MakeRoundedInput(locCard, m_dark, "X", [this]() { commitPositionInputs(); }, 34, false, true);
        m_yInput = MakeRoundedInput(locCard, m_dark, "Y", [this]() { commitPositionInputs(); }, 34, false, true);
        m_allInputs.push_back(m_xInput);
        m_allInputs.push_back(m_yInput);
        locSz->Add(xyRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        addPositionRows(locCard, locSz);

        auto* rotRow = new wxBoxSizer(wxHORIZONTAL);
        rotRow->Add(makeFormLabel(locCard, "旋转角度", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_rotInput = MakeRoundedInput(locCard, m_dark, "0°", [this]() {
            double deg = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_rotInput.ctrl->GetValue()), deg))
            {
                if (std::abs(deg - m_state.value("rotation_deg", 0.0)) > 1e-3)
                    commitPatch({{"rotation_deg", deg}});
            }
        }, 36, false, true);
        m_allInputs.push_back(m_rotInput);
        rotRow->Add(m_rotInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* rot90Btn = new MacToolbarButton(locCard, wxID_ANY, wxString::FromUTF8("+90°"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        rot90Btn->SetMinHeightDip(26);
        rot90Btn->SetFlexibleWidth(false);
        rot90Btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const double cur = m_state.value("rotation_deg", 0.0);
            commitPatch({{"rotation_deg", std::fmod(cur + 90.0, 360.0)}});
        });
        m_innerBtns.push_back(rot90Btn);
        rotRow->Add(rot90Btn, 0, wxALIGN_CENTER_VERTICAL);
        locSz->Add(rotRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // Mount State: Two-state colored buttons ("正常贴装" emerald green / "不贴装" crimson red)
        auto* schDnpRow = new wxBoxSizer(wxHORIZONTAL);
        locSz->Add(makeFormLabel(locCard, "贴装状态", 72), 0, wxBOTTOM, FromDIP(4));
        m_mountNormalBtn = new MountStateToggleBtn(
            locCard, "正常贴装", MountStateToggleBtn::Tone::NormalGreen, m_dark, true,
            [this]() {
                const bool curDnp = m_state.value("dnp", false) ||
                                    lixteen::pcb::IsComponentValueMarkedNc(m_state.value("value", std::string()));
                if (curDnp) commitPatch({{"dnp", false}});
            });
        m_mountDnpBtn = new MountStateToggleBtn(
            locCard, "不贴装", MountStateToggleBtn::Tone::DnpRed, m_dark, false,
            [this]() {
                const bool curDnp = m_state.value("dnp", false) ||
                                    lixteen::pcb::IsComponentValueMarkedNc(m_state.value("value", std::string()));
                if (!curDnp) commitPatch({{"dnp", true}});
            });
        schDnpRow->Add(m_mountNormalBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        schDnpRow->Add(m_mountDnpBtn, 1, wxALIGN_CENTER_VERTICAL);
        locSz->Add(schDnpRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        m_dnpHintLbl = new wxStaticText(locCard, wxID_ANY, wxString::FromUTF8("正常贴装 · 计入 BOM 与 3D 完整模型"),
                                        wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT | wxST_ELLIPSIZE_END);
        m_dnpHintLbl->SetMinSize(wxSize(0, -1));
        m_dnpHintLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
        locSz->Add(m_dnpHintLbl, 0, wxEXPAND);

        auto* locOut = new wxBoxSizer(wxVERTICAL);
        locOut->Add(locSz, 1, wxEXPAND | wxALL, FromDIP(10));
        locCard->SetSizer(locOut);

        // ---- Inline Common Attributes (Voltage / Tolerance / Manufacturer / MPN / LCSC) ----
        buildInlineCommonAttributesSection(m_generalPanel, genSz);

        // ---- Disclosure 1 (Collapsed by default): Footprint Live Preview & Quick Swap ----
        auto* fpCard = addCollapsibleSection(m_generalPanel, genSz, "封装实时预览（实板几何）", false);
        auto* fpSz   = new wxBoxSizer(wxVERTICAL);

        m_schFpBlock = new wxPanel(fpCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* fpBlkSz = new wxBoxSizer(wxVERTICAL);
        m_fpCanvas    = new FootprintPreviewCanvas(m_schFpBlock, 124, m_dark, true);
        fpBlkSz->Add(m_fpCanvas, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
        m_schFpBlock->SetSizer(fpBlkSz);
        fpSz->Add(m_schFpBlock, 0, wxEXPAND);

        auto* fpVisRow = new wxBoxSizer(wxHORIZONTAL);
        auto* qSwapBtn = new MacToolbarButton(
            fpCard, wxID_ANY, wxString::FromUTF8("按值/封装快速替换器件..."),
            MacIconId::PartsDb, MacButtonVariant::Capsule);
        qSwapBtn->SetMinHeightDip(26);
        qSwapBtn->SetFlexibleWidth(true, 80);
        qSwapBtn->SetToolTip(wxString::FromUTF8(
            "以当前 Value、封装及耐压参数自动筛选标准库候选物料，原地替换不断线"));
        qSwapBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_valInput.ctrl)
            {
                const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
                if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
            }
            commitPatch({{"trigger_quick_swap", true}});
        });
        m_innerBtns.push_back(qSwapBtn);
        fpVisRow->Add(qSwapBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_fpEye = new MiniVectorToggleIcon(fpCard, MiniVectorToggleIcon::Kind::Eye, m_dark, false,
                                           "显示 / 隐藏封装文字",
                                           [this](bool aVis) { commitPatch({{"footprint_visible", aVis}}); });
        m_iconToggles.push_back(m_fpEye);
        fpVisRow->Add(m_fpEye, 0, wxALIGN_CENTER_VERTICAL);
        fpSz->Add(fpVisRow, 0, wxEXPAND);

        auto* fpOut = new wxBoxSizer(wxVERTICAL);
        fpOut->Add(fpSz, 1, wxEXPAND | wxALL, FromDIP(10));
        fpCard->SetSizer(fpOut);

        // ---- Disclosure 2 (Collapsed by default): Manufacturing, Description & Advanced ----
        auto* mfgCard = addCollapsibleSection(m_generalPanel, genSz, "制造、描述与高级（默认折叠）", false);
        auto* mSz     = new wxBoxSizer(wxVERTICAL);

        auto* dirRow = new wxBoxSizer(wxHORIZONTAL);
        m_schRotSeg  = new MacSegmentedControl(mfgCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("0°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("90°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("180°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("270°"), wxEmptyString},
        });
        m_schRotSeg->SetUseParentBg(true);
        m_schRotSeg->SetSegmentMetricsDip(28, 22);
        m_schRotSeg->SetFlexibleWidth(true, 96);
        m_schRotSeg->SetOnChanged([this](int aIdx) {
            commitPatch({{"rotation_deg", static_cast<double>(aIdx * 90)}});
        });
        m_innerSegs.push_back(m_schRotSeg);
        dirRow->Add(m_schRotSeg, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_schMirrorBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("镜像"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        m_schMirrorBtn->SetMinHeightDip(24);
        m_schMirrorBtn->SetFlexibleWidth(false);
        m_schMirrorBtn->SetStatusDot(true, false);
        m_schMirrorBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPatch({{"mirror_x", !m_state.value("mirror_x", false)}});
        });
        m_innerBtns.push_back(m_schMirrorBtn);
        dirRow->Add(m_schMirrorBtn, 0, wxALIGN_CENTER_VERTICAL);
        mSz->Add(dirRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* unitRow = new wxBoxSizer(wxHORIZONTAL);
        unitRow->Add(makeFormLabel(mfgCard, "单元", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_schUnitLbl = makeValLabel(mfgCard, "第 1 单元 / 共 1 单元");
        unitRow->Add(m_schUnitLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(unitRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* libRow = new wxBoxSizer(wxHORIZONTAL);
        libRow->Add(makeFormLabel(mfgCard, "符号库", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_schLibLbl = makeValLabel(mfgCard, "-");
        libRow->Add(m_schLibLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(libRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* descRow = new wxBoxSizer(wxHORIZONTAL);
        descRow->Add(makeFormLabel(mfgCard, "描述", 50), 0, wxALIGN_TOP | wxTOP | wxRIGHT, FromDIP(6));
        m_descInput = MakeRoundedInput(mfgCard, m_dark, "器件功能描述...", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_descInput.ctrl->GetValue()));
            if (v != m_state.value("description", std::string())) commitPatch({{"description", v}});
        }, 44, true);
        m_allInputs.push_back(m_descInput);
        descRow->Add(m_descInput.shell, 1, wxEXPAND);
        mSz->Add(descRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_schNoSimBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("免仿真"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        m_schNoSimBtn->SetMinHeightDip(24);
        m_schNoSimBtn->SetFlexibleWidth(true, 56);
        m_schNoSimBtn->SetStatusDot(true, false);
        m_schNoSimBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPatch({{"exclude_from_sim", !m_state.value("exclude_from_sim", false)}});
        });
        m_innerBtns.push_back(m_schNoSimBtn);
        mSz->Add(m_schNoSimBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // Advanced view launchers: Custom Params / Pins / Native Full Properties
        auto* advRow1 = new wxBoxSizer(wxHORIZONTAL);
        auto* paramBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("扩展参数"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        paramBtn->SetMinHeightDip(25);
        paramBtn->SetFlexibleWidth(true, 56);
        paramBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(3); });
        m_innerBtns.push_back(paramBtn);

        auto* pinsBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("引脚清单"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        pinsBtn->SetMinHeightDip(25);
        pinsBtn->SetFlexibleWidth(true, 56);
        pinsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(1); });
        m_innerBtns.push_back(pinsBtn);

        advRow1->Add(paramBtn, 1, wxRIGHT, FromDIP(6));
        advRow1->Add(pinsBtn, 1);
        mSz->Add(advRow1, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* nativeBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("全部原生属性"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        nativeBtn->SetMinHeightDip(25);
        nativeBtn->SetFlexibleWidth(true, 76);
        nativeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(2); });
        m_innerBtns.push_back(nativeBtn);
        mSz->Add(nativeBtn, 0, wxEXPAND);

        auto* mOut = new wxBoxSizer(wxVERTICAL);
        mOut->Add(mSz, 1, wxEXPAND | wxALL, FromDIP(10));
        mfgCard->SetSizer(mOut);

        m_generalPanel->SetSizer(genSz);
        aScrollSz->Add(m_generalPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // ---- Secondary Sub-Views: Pins (1) & Parameters (3) ----
        buildParametersSubPanel(aScrollSz);

        m_pinsTabPanel = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        auto* pinTabSz = new wxBoxSizer(wxVERTICAL);
        auto* pinCard  = new MacCardPanel(m_pinsTabPanel, 10);
        m_sectionCards.push_back(pinCard);
        m_pinsPanel = new wxPanel(pinCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        m_pinsSizer = new wxBoxSizer(wxVERTICAL);
        m_pinsPanel->SetSizer(m_pinsSizer);
        auto* pinCardOut = new wxBoxSizer(wxVERTICAL);
        pinCardOut->Add(m_pinsPanel, 1, wxEXPAND | wxALL, FromDIP(8));
        pinCard->SetSizer(pinCardOut);
        pinTabSz->Add(pinCard, 1, wxEXPAND | wxALL, FromDIP(6));
        m_pinsTabPanel->SetSizer(pinTabSz);
        m_pinsTabPanel->Hide();
        aScrollSz->Add(m_pinsTabPanel, 1, wxEXPAND);
    }

    void buildParametersSubPanel(wxBoxSizer* aScrollSz)
    {
        m_paramsTabPanel = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        auto* ptSz       = new wxBoxSizer(wxVERTICAL);
        auto* paramCard  = new MacCardPanel(m_paramsTabPanel, 10);
        m_sectionCards.push_back(paramCard);
        auto* pcOut = new wxBoxSizer(wxVERTICAL);

        auto* addBtn = new MacToolbarButton(paramCard, wxID_ANY, wxString::FromUTF8("+ 添加自定义参数"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        addBtn->SetMinHeightDip(26);
        addBtn->SetFlexibleWidth(true, 80);
        addBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptAddCustomField(); });
        m_innerBtns.push_back(addBtn);
        pcOut->Add(addBtn, 0, wxEXPAND | wxALL, FromDIP(8));

        m_paramsContainer = new wxPanel(paramCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
        m_paramsSizer     = new wxBoxSizer(wxVERTICAL);
        m_paramsContainer->SetSizer(m_paramsSizer);
        pcOut->Add(m_paramsContainer, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
        paramCard->SetSizer(pcOut);

        ptSz->Add(paramCard, 1, wxEXPAND | wxALL, FromDIP(6));
        m_paramsTabPanel->SetSizer(ptSz);
        m_paramsTabPanel->Hide();
        aScrollSz->Add(m_paramsTabPanel, 1, wxEXPAND);
    }

    void syncSubTabVisibility()
    {
        const bool isParams = (m_isPcb && m_subTabIdx == 1) || (!m_isPcb && m_subTabIdx == 3);
        const bool isPins   = (!m_isPcb && m_subTabIdx == 1);
        const bool isNative = (m_subTabIdx == 2);

        if (m_returnBar) m_returnBar->Show(m_subTabIdx != 0);
        if (m_subViewLbl)
        {
            if (isParams) m_subViewLbl->SetLabel(wxString::FromUTF8("自定义参数"));
            else if (isPins) m_subViewLbl->SetLabel(wxString::FromUTF8("引脚清单"));
            else if (isNative) m_subViewLbl->SetLabel(wxString::FromUTF8("全部原生属性"));
            else m_subViewLbl->SetLabel(wxEmptyString);
        }

        if (isParams && m_pendingFieldsDirty)
        {
            m_lastFieldsSig      = m_pendingFieldsSig;
            m_pendingFieldsDirty = false;
            rebuildParametersList(m_pendingFields);
        }
        if (isPins && m_pendingPinsDirty && !m_isPcb && m_pinsPanel)
        {
            m_lastPinsSig      = m_pendingPinsSig;
            m_pendingPinsDirty = false;
            rebuildPinsTable(m_pendingPins);
        }
        if (m_generalPanel) m_generalPanel->Show(m_subTabIdx == 0);
        if (m_paramsTabPanel) m_paramsTabPanel->Show(isParams);
        if (m_pinsTabPanel) m_pinsTabPanel->Show(isPins);

        if (m_scroll)
        {
            m_scroll->Show(!isNative);
            RefreshSequoiaVerticalScroll(m_scroll);
        }
        Layout();
    }

    void updatePcbSymbolPreviewAndPins(const nlohmann::json& aState,
                                       const std::string&    aRef,
                                       const std::string&    aVal,
                                       const std::string&    aFpKey,
                                       bool                  aDnp)
    {
        if (!m_symCanvas || !m_host) return;
        const std::string uuid = aState.value("uuid", std::string());
        const std::string padNetsSig = aState.contains("pad_nets") ? aState["pad_nets"].dump() : "";
        const std::string sig = uuid + "|" + aRef + "|" + aVal + "|" + (aDnp ? "1" : "0") + "|" + padNetsSig;
        if (sig == m_lastSymPreviewSig) return;
        m_lastSymPreviewSig = sig;
        m_selectedPinNum.clear();
        m_symCanvas->SetHighlightedPinNumber("");
        m_pcbPinRows.clear();

        // Map PCB pad_number -> net_name as authoritative board net fallback
        std::map<std::string, std::string> pcbPadNets;
        if (aState.contains("pad_nets") && aState["pad_nets"].is_object())
        {
            for (auto it = aState["pad_nets"].begin(); it != aState["pad_nets"].end(); ++it)
            {
                if (it.value().is_string())
                    pcbPadNets[it.key()] = it.value().get<std::string>();
            }
        }

        nlohmann::json symPrev;
        const bool gotLiveSch = !aRef.empty() && m_host->QuerySchematicSymbolPreviewByRefJson(aRef, symPrev);

        if (gotLiveSch)
        {
            RealKiCadSymbolGeom geom;
            geom.hidePinNames   = symPrev.value("hide_pin_names", false);
            geom.hidePinNumbers = symPrev.value("hide_pin_nums", false);

            if (symPrev.contains("rects") && symPrev["rects"].is_array())
            {
                for (const auto& r : symPrev["rects"])
                {
                    if (!r.is_object()) continue;
                    RealKiCadSymRect rr;
                    rr.x1 = r.value("x1", 0.0); rr.y1 = r.value("y1", 0.0);
                    rr.x2 = r.value("x2", 0.0); rr.y2 = r.value("y2", 0.0);
                    rr.fillType = r.value("fill", 0);
                    rr.unit     = r.value("unit", 0);
                    geom.rects.push_back(rr);
                }
            }
            if (symPrev.contains("polylines") && symPrev["polylines"].is_array())
            {
                for (const auto& pl : symPrev["polylines"])
                {
                    if (!pl.is_object() || !pl.contains("pts") || !pl["pts"].is_array()) continue;
                    RealKiCadSymPolyline rp;
                    rp.fillType = pl.value("fill", 0);
                    rp.unit     = pl.value("unit", 0);
                    for (const auto& pt : pl["pts"])
                    {
                        if (pt.is_array() && pt.size() >= 2)
                            rp.pts.emplace_back(pt[0].get<double>(), pt[1].get<double>());
                    }
                    if (rp.pts.size() >= 2) geom.polylines.push_back(std::move(rp));
                }
            }
            if (symPrev.contains("circles") && symPrev["circles"].is_array())
            {
                for (const auto& c : symPrev["circles"])
                {
                    if (!c.is_object()) continue;
                    RealKiCadSymCircle rc;
                    rc.cx = c.value("cx", 0.0); rc.cy = c.value("cy", 0.0); rc.r = c.value("r", 0.0);
                    rc.fillType = c.value("fill", 0);
                    rc.unit     = c.value("unit", 0);
                    geom.circles.push_back(rc);
                }
            }
            if (symPrev.contains("arcs") && symPrev["arcs"].is_array())
            {
                for (const auto& a : symPrev["arcs"])
                {
                    if (!a.is_object()) continue;
                    RealKiCadSymArc ra;
                    ra.sx = a.value("sx", 0.0); ra.sy = a.value("sy", 0.0);
                    ra.mx = a.value("mx", 0.0); ra.my = a.value("my", 0.0);
                    ra.ex = a.value("ex", 0.0); ra.ey = a.value("ey", 0.0);
                    ra.fillType = a.value("fill", 0);
                    ra.unit     = a.value("unit", 0);
                    geom.arcs.push_back(ra);
                }
            }
            if (symPrev.contains("pins") && symPrev["pins"].is_array())
            {
                for (const auto& p : symPrev["pins"])
                {
                    if (!p.is_object()) continue;
                    RealKiCadSymPin rp;
                    rp.x      = p.value("x", 0.0);
                    rp.y      = p.value("y", 0.0);
                    rp.angDeg = p.value("ang", 0.0);
                    rp.length = p.value("len", 2.54);
                    rp.number = p.value("number", std::string());
                    rp.name   = p.value("name", std::string());
                    rp.unit   = std::max(1, p.value("unit", 1));
                    rp.hidden = p.value("hidden", false);
                    geom.pins.push_back(rp);

                    PcbPinVerifyRow row;
                    row.number = rp.number;
                    row.name   = rp.name;
                    row.type   = p.value("type", std::string());
                    row.net    = p.value("net", std::string());
                    auto itPcb = pcbPadNets.find(row.number);
                    if (itPcb != pcbPadNets.end() && !itPcb->second.empty())
                        row.net = itPcb->second;
                    m_pcbPinRows.push_back(std::move(row));
                }
            }

            geom.valid = !geom.pins.empty() || !geom.rects.empty() || !geom.polylines.empty() ||
                         !geom.circles.empty() || !geom.arcs.empty();

            const std::string libIdStr = symPrev.value("lib_id", std::string());
            const std::string shortSym = ShortFootprintDisplay(libIdStr);
            const int unit     = std::max(1, symPrev.value("unit", 1));
            const int unitCnt  = std::max(1, symPrev.value("unit_count", 1));

            if (m_pcbSymTitleLbl)
            {
                m_pcbSymTitleLbl->SetLabel(wxString::FromUTF8(shortSym.empty() ? aRef : shortSym));
                m_pcbSymTitleLbl->SetToolTip(wxString::FromUTF8("原理图符号: " + (libIdStr.empty() ? aRef : libIdStr)));
            }
            if (m_pcbSymUnitLbl)
            {
                std::string ut = "Unit " + std::to_string(unit) + "/" + std::to_string(unitCnt) +
                                 " · " + std::to_string(m_pcbPinRows.size()) + "P";
                m_pcbSymUnitLbl->SetLabel(wxString::FromUTF8(ut));
            }
            m_symCanvas->SetLiveSymbolGeom(geom, libIdStr, aVal, unit, aDnp);
        }
        else
        {
            // Fallback when PCB has no linked schematic open: look up in unified PartsDatabase
            auto& db = m_host->GetPartsDatabase();
            const std::string partId = aState.value("part_id", std::string());
            const library::PartRecord* part = !partId.empty() ? db.FindPart(partId) : nullptr;
            if (!part && !aVal.empty())
                part = db.MatchBestPart(aRef, aVal, aFpKey);
            if (part)
            {
                const std::string symPath = m_host->ResolveGlobalSymbolLibPath(part->symbol_lib_id);
                m_symCanvas->SetPartSymbol(part, 1, symPath);
                m_symCanvas->SetDnpOverlay(aDnp);
                if (m_pcbSymTitleLbl) m_pcbSymTitleLbl->SetLabel(wxString::FromUTF8(ShortFootprintDisplay(part->symbol_lib_id)));
            }
            else
            {
                m_symCanvas->SetSymbolById(aVal.empty() ? aRef : aVal, aVal, 1, {});
                m_symCanvas->SetDnpOverlay(aDnp);
                if (m_pcbSymTitleLbl) m_pcbSymTitleLbl->SetLabel(wxString::FromUTF8(aRef + "（未关联原理图）"));
            }

            for (const auto& kv : pcbPadNets)
            {
                PcbPinVerifyRow row;
                row.number = kv.first;
                row.name   = "-";
                row.net    = kv.second;
                m_pcbPinRows.push_back(std::move(row));
            }
            if (m_pcbSymUnitLbl)
            {
                m_pcbSymUnitLbl->SetLabel(wxString::FromUTF8(std::to_string(m_pcbPinRows.size()) + " 焊盘"));
            }
        }

        // Natural numeric sort by pin number (1, 2, ..., 10, 25, A1, B1)
        std::sort(m_pcbPinRows.begin(), m_pcbPinRows.end(),
                  [](const PcbPinVerifyRow& a, const PcbPinVerifyRow& b) {
                      auto toInt = [](const std::string& s, int& out) -> bool {
                          if (s.empty()) return false;
                          for (char ch : s) if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
                          out = std::atoi(s.c_str());
                          return true;
                      };
                      int ia = 0, ib = 0;
                      const bool na = toInt(a.number, ia);
                      const bool nb = toInt(b.number, ib);
                      if (na && nb) return ia < ib;
                      if (na != nb) return na;
                      return a.number < b.number;
                  });
        rebuildPcbPinVerifyList();
    }

    void rebuildPcbPinVerifyList()
    {
        if (!m_pcbPinVList) return;

        std::string query;
        if (m_pcbPinFilter.ctrl)
        {
            query = TrimAsciiCopy(SafeUtf8(m_pcbPinFilter.ctrl->GetValue()));
            for (char& ch : query) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }

        std::vector<PcbPinVerifyRow> filtered;
        filtered.reserve(m_pcbPinRows.size());
        auto lower = [](std::string s) {
            for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return s;
        };
        for (const auto& row : m_pcbPinRows)
        {
            if (!query.empty() &&
                lower(row.number).find(query) == std::string::npos &&
                lower(row.name).find(query) == std::string::npos &&
                lower(row.net).find(query) == std::string::npos)
            {
                continue;
            }
            filtered.push_back(row);
        }

        const wxString emptyHint = wxString::FromUTF8(
            m_pcbPinRows.empty() ? "未检测到对应原理图引脚信息" : "无匹配引脚");
        m_pcbPinVList->SetRows(std::move(filtered), m_selectedPinNum, emptyHint);
    }

    void updateEmbeddedFootprintPreview(const nlohmann::json& aState,
                                        const std::string&    aFpKey,
                                        const std::string&    aPartId,
                                        const std::string&    aRef,
                                        const std::string&    aVal,
                                        const std::string&    aLibId)
    {
        if (!m_fpCanvas || !m_host) return;
        const std::string uuid        = aState.value("uuid", std::string());
        const bool        hasLivePrev = aState.contains("live_fp_preview") && aState["live_fp_preview"].is_object();
        const std::string sig = uuid + "|" + aFpKey + "|" + aPartId + "|" + aRef + "|" + aVal + "|" + (hasLivePrev ? "L" : "D");
        if (sig == m_lastFpPreviewSig) return;
        m_lastFpPreviewSig = sig;

        auto&                      db   = m_host->GetPartsDatabase();
        const library::PartRecord* part = nullptr;
        if (!aPartId.empty()) part = db.FindPart(aPartId);
        if (!part && !aVal.empty()) part = db.MatchBestPart(aRef.empty() ? aLibId : aRef, aVal, aFpKey);

        if (hasLivePrev)
        {
            const auto& lp = aState["live_fp_preview"];
            library::FootprintPreviewGeometry liveGeom;
            liveGeom.from_real_disk_file = true;
            liveGeom.missing_disk_mod    = false;
            liveGeom.body_w_mm           = lp.value("body_w_mm", 2.0);
            liveGeom.body_h_mm           = lp.value("body_h_mm", 1.25);
            liveGeom.smd_pad_count       = lp.value("smd_count", 0);
            liveGeom.tht_pad_count       = lp.value("tht_count", 0);
            if (lp.contains("pads") && lp["pads"].is_array())
            {
                liveGeom.pads.reserve(lp["pads"].size());
                for (const auto& pj : lp["pads"])
                {
                    if (!pj.is_object()) continue;
                    library::FootprintPadPreview pp;
                    pp.number       = pj.value("n", std::string());
                    pp.x_mm         = pj.value("x", 0.0);
                    pp.y_mm         = pj.value("y", 0.0);
                    pp.w_mm         = pj.value("w", 0.5);
                    pp.h_mm         = pj.value("h", 0.5);
                    pp.rot_deg      = pj.value("r", 0.0);
                    pp.drill_mm     = pj.value("d", 0.0);
                    pp.is_thru_hole = pj.value("tht", false);
                    pp.is_circle    = pj.value("c", false);
                    liveGeom.pads.push_back(std::move(pp));
                }
            }
            if (lp.contains("silk") && lp["silk"].is_array())
            {
                liveGeom.silk_lines.reserve(lp["silk"].size());
                for (const auto& sj : lp["silk"])
                {
                    if (sj.is_array() && sj.size() >= 4)
                    {
                        liveGeom.silk_lines.push_back({sj[0].get<double>(), sj[1].get<double>(),
                                                       sj[2].get<double>(), sj[3].get<double>()});
                    }
                }
            }

            if (!liveGeom.pads.empty() || !liveGeom.silk_lines.empty())
            {
                const std::string fpShort = aState.value("footprint_name", ShortFootprintDisplay(aFpKey));
                library::FootprintRecord synth;
                synth.footprint_id  = fpShort;
                synth.standard_code = fpShort;
                synth.display_name  = fpShort;
                synth.kicad_fpid    = aFpKey;
                synth.pin_count     = liveGeom.smd_pad_count + liveGeom.tht_pad_count;
                synth.body_w_mm     = liveGeom.body_w_mm;
                synth.body_h_mm     = liveGeom.body_h_mm;
                synth.mount_type    = (liveGeom.tht_pad_count > 0 && liveGeom.smd_pad_count == 0) ? "THT" : "SMD";
                m_fpCanvas->Show(true);
                m_fpCanvas->SetPartContext(part);
                m_fpCanvas->SetData(&synth, liveGeom);
                return;
            }
        }

        std::string fpKey = aFpKey;
        if (fpKey.empty() && part) fpKey = part->footprint_id;

        if (fpKey.empty())
        {
            if (m_schFpBlock) m_schFpBlock->Show(false);
            else m_fpCanvas->Show(false);
            m_fpCanvas->SetPartContext(part);
            m_fpCanvas->SetData(nullptr, library::FootprintPreviewGeometry{});
            return;
        }
        const auto* fpRec = db.FindFootprint(fpKey);
        const auto  geom  = db.GetFootprintPreview(fpKey);

        if (geom.missing_disk_mod || (!fpRec && geom.pads.empty()))
        {
            if (m_schFpBlock) m_schFpBlock->Show(false);
            else m_fpCanvas->Show(false);
            return;
        }

        if (m_schFpBlock) m_schFpBlock->Show(true);
        m_fpCanvas->Show(true);
        library::FootprintRecord synth;
        if (!fpRec)
        {
            const std::string n = ShortFootprintDisplay(fpKey);
            synth.footprint_id  = n;
            synth.standard_code = n;
            synth.display_name  = n;
            synth.kicad_fpid    = fpKey;
            synth.pin_count     = geom.smd_pad_count + geom.tht_pad_count;
            synth.pitch_mm      = geom.pitch_mm;
            synth.body_w_mm     = geom.body_w_mm;
            synth.body_h_mm     = geom.body_h_mm;
            synth.mount_type    = (geom.tht_pad_count > 0 && geom.smd_pad_count == 0) ? "THT" : "SMD";
            fpRec               = &synth;
        }
        m_fpCanvas->SetPartContext(part);
        m_fpCanvas->SetData(fpRec, geom);
    }

    void rebuildParametersList(const nlohmann::json& aFields)
    {
        if (!m_paramsContainer || !m_paramsSizer) return;
        m_paramsContainer->Freeze();
        SafeClearSizer(m_paramsSizer);

        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        m_paramsContainer->SetBackgroundColour(c.cardBg);

        if (!aFields.is_array() || aFields.empty())
        {
            auto* emptyLbl = new wxStaticText(m_paramsContainer, wxID_ANY,
                                              wxString::FromUTF8("暂无扩展参数，可点击上方按钮添加 LCSC / 型号 / 规格"),
                                              wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
            emptyLbl->SetMinSize(wxSize(0, -1));
            emptyLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
            emptyLbl->SetBackgroundColour(c.cardBg);
            emptyLbl->SetForegroundColour(c.textSecondary);
            m_paramsSizer->Add(emptyLbl, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));
        }
        else
        {
            for (const auto& f : aFields)
            {
                if (!f.is_object()) continue;
                const std::string fname = f.value("name", std::string());
                const std::string fval  = f.value("value", std::string());
                const bool        fvis  = f.value("visible", false);
                if (fname.empty()) continue;

                auto* row = new wxBoxSizer(wxHORIZONTAL);
                auto* lbl = new wxStaticText(m_paramsContainer, wxID_ANY, wxString::FromUTF8(fname),
                                             wxDefaultPosition, FromDIP(wxSize(LixteenScaleUiDip(54), -1)),
                                             wxALIGN_RIGHT | wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
                lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
                lbl->SetBackgroundColour(c.cardBg);
                lbl->SetForegroundColour(c.textSecondary);
                row->Add(lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

                auto inp = MakeRoundedInput(m_paramsContainer, m_dark, "", nullptr, 38);
                inp.ctrl->ChangeValue(wxString::FromUTF8(fval));
                auto* ctrlPtr    = inp.ctrl;
                auto commitField = [this, fname, fval, ctrlPtr]() {
                    if (!ctrlPtr || ctrlPtr->IsBeingDeleted()) return;
                    const std::string nv = TrimAsciiCopy(SafeUtf8(ctrlPtr->GetValue()));
                    if (nv != fval)
                    {
                        CallAfter([this, fname, nv]() {
                            if (!IsBeingDeleted())
                                commitPatch({{"set_field", {{"name", fname}, {"value", nv}}}});
                        });
                    }
                };
                ctrlPtr->Bind(wxEVT_TEXT_ENTER, [commitField](wxCommandEvent&) { commitField(); });
                ctrlPtr->Bind(wxEVT_KILL_FOCUS, [commitField](wxFocusEvent& e) { commitField(); e.Skip(); });
                row->Add(inp.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

                auto* eye = new MiniVectorToggleIcon(
                    m_paramsContainer, MiniVectorToggleIcon::Kind::Eye, m_dark, fvis,
                    "显示 / 隐藏参数 " + fname,
                    [this, fname](bool aVis) {
                        CallAfter([this, fname, aVis]() {
                            if (!IsBeingDeleted())
                                commitPatch({{"set_field", {{"name", fname}, {"visible", aVis}}}});
                        });
                    });
                row->Add(eye, 0, wxALIGN_CENTER_VERTICAL);
                m_paramsSizer->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
            }
        }
        m_paramsContainer->Layout();
        m_paramsContainer->Thaw();
    }

    void rebuildPinsTable(const nlohmann::json& aPins)
    {
        if (!m_pinsPanel || !m_pinsSizer) return;
        m_pinsPanel->Freeze();
        SafeClearSizer(m_pinsSizer);

        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        m_pinsPanel->SetBackgroundColour(c.cardBg);

        auto* hdr    = new wxBoxSizer(wxHORIZONTAL);
        auto  addHdr = [&](const char* t, int wDip, int prop) {
            auto* st = new wxStaticText(m_pinsPanel, wxID_ANY, wxString::FromUTF8(t),
                                        wxDefaultPosition,
                                        wDip > 0 ? FromDIP(wxSize(wDip, -1)) : wxDefaultSize,
                                        wxST_ELLIPSIZE_END);
            if (prop > 0) st->SetMinSize(wxSize(0, -1));
            st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
            st->SetBackgroundColour(c.cardBg);
            st->SetForegroundColour(c.textSecondary);
            hdr->Add(st, prop, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        };
        addHdr("引脚", 30, 0);
        addHdr("名称", 0, 1);
        addHdr("类型", 40, 0);
        addHdr("网络", 0, 1);
        m_pinsSizer->Add(hdr, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        if (!aPins.is_array() || aPins.empty())
        {
            auto* st = new wxStaticText(m_pinsPanel, wxID_ANY, wxString::FromUTF8("该符号无可用引脚信息"));
            st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            st->SetBackgroundColour(c.cardBg);
            st->SetForegroundColour(c.textSecondary);
            m_pinsSizer->Add(st, 0, wxALL, FromDIP(4));
        }
        else
        {
            int idx = 0;
            for (const auto& p : aPins)
            {
                if (!p.is_object()) continue;
                auto* rPanel       = new wxPanel(m_pinsPanel, wxID_ANY);
                const wxColour rBg = (idx++ % 2 == 0) ? c.cardBg : c.inputBg;
                rPanel->SetBackgroundColour(rBg);
                auto* rSz     = new wxBoxSizer(wxHORIZONTAL);
                auto  addCell = [&](const std::string& txt, int wDip, int prop, const wxColour& fg, bool bold = false) {
                    auto* st = new wxStaticText(rPanel, wxID_ANY, wxString::FromUTF8(txt.empty() ? "-" : txt),
                                                wxDefaultPosition,
                                                wDip > 0 ? FromDIP(wxSize(wDip, -1)) : wxDefaultSize,
                                                wxST_ELLIPSIZE_END | (wDip > 0 ? wxST_NO_AUTORESIZE : 0));
                    if (prop > 0) st->SetMinSize(wxSize(0, -1));
                    st->SetFont(LixteenMakeUiFont(bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL, -1.0));
                    st->SetBackgroundColour(rBg);
                    st->SetForegroundColour(fg);
                    rSz->Add(st, prop, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                };
                const std::string net = p.value("net", std::string());
                addCell(p.value("number", std::string()), 30, 0, c.textPrimary, true);
                addCell(p.value("name", std::string()), 0, 1, c.textPrimary);
                addCell(p.value("type", std::string()), 40, 0, c.textSecondary);
                addCell(net, 0, 1, net.empty() ? c.textSecondary : c.softBlueFg, !net.empty());
                rPanel->SetSizer(rSz);
                m_pinsSizer->Add(rPanel, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(2));
            }
        }
        m_pinsPanel->Layout();
        m_pinsPanel->Thaw();
    }

    void promptAddCustomField()
    {
        std::string rawName;
        if (!ShowSequoiaTextPrompt(this, "添加器件参数",
                                   "请输入参数名称（例如 LCSC、MPN、Manufacturer、Specs）：",
                                   "", rawName, "下一步"))
            return;
        const std::string fn = TrimAsciiCopy(rawName);
        if (fn.empty()) return;

        std::string rawVal;
        if (!ShowSequoiaTextPrompt(this, "添加器件参数",
                                   "请输入参数「" + fn + "」的值：",
                                   "", rawVal, "添加"))
            return;
        const std::string fv = TrimAsciiCopy(rawVal);
        commitPatch({{"set_field", {{"name", fn}, {"value", fv}, {"visible", false}}}});
    }

    struct InlineCommonAttrRow
    {
        std::string              canonicalName;
        std::vector<std::string> aliases;
        std::string              activeFieldName;
        std::string              currentValue;
        bool                     currentVisible = false;
        RoundedInputBox          input;
        MiniVectorToggleIcon*    eye            = nullptr;
    };

    static std::string NormFieldKeyLower(const std::string& aRaw)
    {
        std::string out;
        out.reserve(aRaw.size());
        for (unsigned char ch : aRaw)
        {
            if (ch == ' ' || ch == '_' || ch == '-')
                continue;
            out.push_back(static_cast<char>(std::tolower(ch)));
        }
        return out;
    }

    void buildInlineCommonAttributesSection(wxWindow* aParent, wxBoxSizer* aTargetSz)
    {
        m_commonAttrs.clear();
        auto* attrCard = addCollapsibleSection(aParent, aTargetSz, "常用选型参数（电压 / 厂商 / 料号）", true);
        auto* attrSz   = new wxBoxSizer(wxVERTICAL);

        struct SpecDef
        {
            const char*              labelZh;
            const char*              canonical;
            const char*              hint;
            std::vector<std::string> aliases;
        };
        const std::vector<SpecDef> defs = {
            {"额定电压", "Voltage", "如 16V / 25V / 50V",
             {"Voltage", "RatedVoltage", "Rated Voltage", "耐压", "额定电压", "工作电压"}},
            {"精度/材质", "Tolerance", "如 1% / ±10% X7R",
             {"Tolerance", "Dielectric", "Specs", "精度", "材质", "温漂", "精度/材质"}},
            {"制造商", "Manufacturer", "如 Murata / Yageo / TI",
             {"Manufacturer", "MFR", "Mfg", "Vendor", "Brand", "制造商", "厂商", "厂家", "品牌"}},
            {"厂家料号", "MPN", "如 GRM155R60J475ME47D",
             {"MPN", "ManufacturerPartNumber", "PartNumber", "Part Number", "MFR_PN", "厂家料号", "料号", "型号"}},
            {"立创编号", "LCSC", "如 C19666",
             {"LCSC", "LCSCPart", "LCSC Part", "SupplierPart", "Supplier Part", "立创编号", "立创商城编号"}},
        };

        m_commonAttrs.resize(defs.size());
        for (size_t i = 0; i < defs.size(); ++i)
        {
            const auto& d   = defs[i];
            auto&       row = m_commonAttrs[i];
            row.canonicalName   = d.canonical;
            row.aliases         = d.aliases;
            row.activeFieldName = d.canonical;

            auto* hRow = new wxBoxSizer(wxHORIZONTAL);
            hRow->Add(makeFormLabel(attrCard, d.labelZh, 56), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

            row.input = MakeRoundedInput(attrCard, m_dark, d.hint, [this, i]() {
                if (m_syncing || i >= m_commonAttrs.size()) return;
                auto& r = m_commonAttrs[i];
                if (!r.input.ctrl) return;
                const std::string v = TrimAsciiCopy(SafeUtf8(r.input.ctrl->GetValue()));
                if (v == r.currentValue) return;
                r.currentValue = v;
                commitPatch({{"set_field", {{"name", r.activeFieldName}, {"value", v}, {"visible", r.currentVisible}}}});
            }, 40);
            if (row.input.ctrl)
            {
                row.input.ctrl->Bind(wxEVT_KEY_DOWN, [this, i](wxKeyEvent& aEvt) {
                    if (aEvt.GetKeyCode() == WXK_ESCAPE && i < m_commonAttrs.size())
                    {
                        const auto& r = m_commonAttrs[i];
                        if (r.input.ctrl)
                            r.input.ctrl->ChangeValue(wxString::FromUTF8(r.currentValue));
                        if (m_ownerPlayer)
                        {
                            if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
                        }
                        return;
                    }
                    aEvt.Skip();
                });
            }
            m_allInputs.push_back(row.input);
            hRow->Add(row.input.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

            row.eye = new MiniVectorToggleIcon(
                attrCard, MiniVectorToggleIcon::Kind::Eye, m_dark, false,
                std::string("在画布显示 / 隐藏") + d.labelZh,
                [this, i](bool aVis) {
                    if (m_syncing || i >= m_commonAttrs.size()) return;
                    auto& r = m_commonAttrs[i];
                    r.currentVisible = aVis;
                    const std::string v = r.input.ctrl ? TrimAsciiCopy(SafeUtf8(r.input.ctrl->GetValue())) : r.currentValue;
                    r.currentValue = v;
                    commitPatch({{"set_field", {{"name", r.activeFieldName}, {"value", v}, {"visible", aVis}}}});
                });
            m_iconToggles.push_back(row.eye);
            hRow->Add(row.eye, 0, wxALIGN_CENTER_VERTICAL);

            attrSz->Add(hRow, 0, wxEXPAND | (i + 1 < defs.size() ? wxBOTTOM : 0), FromDIP(7));
        }

        auto* attrOut = new wxBoxSizer(wxVERTICAL);
        attrOut->Add(attrSz, 1, wxEXPAND | wxALL, FromDIP(10));
        attrCard->SetSizer(attrOut);
    }

    void syncInlineCommonAttributes(const nlohmann::json& aFields)
    {
        for (auto& row : m_commonAttrs)
        {
            std::string matchedName = row.canonicalName;
            std::string matchedVal;
            bool        matchedVis  = false;
            bool        found       = false;

            if (aFields.is_array())
            {
                for (const auto& f : aFields)
                {
                    if (!f.is_object()) continue;
                    const std::string fn = f.value("name", std::string());
                    if (fn.empty()) continue;
                    const std::string fnKey = NormFieldKeyLower(fn);
                    for (const std::string& al : row.aliases)
                    {
                        if (fnKey == NormFieldKeyLower(al))
                        {
                            matchedName = fn;
                            matchedVal  = f.value("value", std::string());
                            matchedVis  = f.value("visible", false);
                            found       = true;
                            break;
                        }
                    }
                    if (found) break;
                }
            }

            row.activeFieldName = matchedName;
            row.currentValue    = matchedVal;
            row.currentVisible  = matchedVis;
            if (row.input.ctrl && wxWindow::FindFocus() != row.input.ctrl)
            {
                const wxString wv = wxString::FromUTF8(matchedVal);
                if (row.input.ctrl->GetValue() != wv)
                    row.input.ctrl->ChangeValue(wv);
            }
            if (row.eye)
            {
                row.eye->SetActive(matchedVis);
            }
        }
    }

    std::string buildFootprintPickerContextJson() const
    {
        const int pinCount = (m_state.contains("pins") && m_state["pins"].is_array())
                                 ? static_cast<int>(m_state["pins"].size())
                                 : m_state.value("pad_count", 0);
        const nlohmann::json ctx = {
            {"ref", m_state.value("ref", std::string())},
            {"lib_id", m_state.value("lib_id", std::string())},
            {"value", m_state.value("value", std::string())},
            {"footprint", m_state.value("footprint", std::string())},
            {"description", m_state.value("description", std::string())},
            {"pin_count", pinCount},
        };
        return "@LIXTEEN_CTX:" + ctx.dump();
    }

    void applyMissingUnitAlertTheme()
    {
        if (!m_missingUnitAlertCard) return;
        const wxColour amberBg     = m_dark ? wxColour(66, 44, 16) : wxColour(254, 243, 199);
        const wxColour amberBorder = m_dark ? wxColour(217, 119, 6) : wxColour(245, 158, 11);
        const wxColour amberFg     = m_dark ? wxColour(253, 224, 71) : wxColour(146, 64, 14);
        m_missingUnitAlertCard->SetCardColours(amberBg, amberBorder);
        if (m_missingUnitAlertLbl)
        {
            m_missingUnitAlertLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
            m_missingUnitAlertLbl->SetBackgroundColour(amberBg);
            m_missingUnitAlertLbl->SetForegroundColour(amberFg);
        }
        if (m_placeMissingUnitBtn)
        {
            m_placeMissingUnitBtn->SetBackgroundColour(amberBg);
            m_placeMissingUnitBtn->ApplyTheme(m_dark);
        }
    }

    static std::string FormatUnitLetterName(int aUnit)
    {
        const int idx = std::max(1, aUnit) - 1;
        if (idx < 26)
            return std::string(1, static_cast<char>('A' + idx));
        return std::to_string(aUnit);
    }

    bool syncSchematicMultiUnitControls(const nlohmann::json& aState)
    {
        if (!m_multiUnitPanel || !m_unitCapsulesPanel || !m_unitCapsulesSizer)
            return false;

        const int unitCount = std::max(1, aState.value("unit_count", 1));
        if (unitCount <= 1)
        {
            if (m_multiUnitPanel->IsShown())
            {
                m_multiUnitPanel->Hide();
                m_lastMultiUnitSig.clear();
                m_nextMissingUnitToPlace = 0;
                if (m_generalPanel) m_generalPanel->Layout();
                return true;
            }
            return false;
        }

        const int         activeUnit = std::clamp(aState.value("unit", 1), 1, unitCount);
        const std::string uuid       = aState.value("uuid", std::string());
        const std::string ref        = aState.value("ref", std::string());
        const std::string libId      = aState.value("lib_id", std::string());

        std::set<int>      placedUnits{activeUnit};
        std::set<int>      powerUnits;
        std::vector<int>   missingUnits;
        std::vector<int>   missingPowerUnits;
        if (m_ownerPlayer)
        {
            std::string payload = "LIXTEEN_QUERY_MULTI_UNIT_STATUS:" + nlohmann::json({{"uuid", uuid}}).dump();
            m_ownerPlayer->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_ownerPlayer);
            const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
            if (reply.is_object() && reply.value("ok", false))
            {
                placedUnits.clear();
                if (reply.contains("placed_units") && reply["placed_units"].is_array())
                {
                    for (const auto& v : reply["placed_units"])
                        if (v.is_number_integer()) placedUnits.insert(v.get<int>());
                }
                if (reply.contains("power_units") && reply["power_units"].is_array())
                {
                    for (const auto& v : reply["power_units"])
                        if (v.is_number_integer()) powerUnits.insert(v.get<int>());
                }
                if (reply.contains("missing_units") && reply["missing_units"].is_array())
                {
                    for (const auto& v : reply["missing_units"])
                        if (v.is_number_integer()) missingUnits.push_back(v.get<int>());
                }
                if (reply.contains("missing_power_units") && reply["missing_power_units"].is_array())
                {
                    for (const auto& v : reply["missing_power_units"])
                        if (v.is_number_integer()) missingPowerUnits.push_back(v.get<int>());
                }
            }
            else
            {
                for (int u = 1; u <= unitCount; ++u)
                    if (u != activeUnit) missingUnits.push_back(u);
            }
        }

        std::string sig = uuid + "|" + ref + "|" + libId + "|" + std::to_string(activeUnit) + "/" + std::to_string(unitCount) + "|";
        for (int u : missingUnits) sig += std::to_string(u) + ",";
        sig += "|";
        for (int u : missingPowerUnits) sig += std::to_string(u) + ",";

        bool changed = !m_multiUnitPanel->IsShown();
        if (sig != m_lastMultiUnitSig)
        {
            m_lastMultiUnitSig = sig;
            changed            = true;

            const SequoiaInspectorColors c = GetSequoiaInspectorColors();
            m_unitCapsulesPanel->Freeze();
            SafeClearSizer(m_unitCapsulesSizer);
            m_unitCapsulesPanel->SetBackgroundColour(c.cardBg);

            const int maxCapsules = std::min(unitCount, 16);
            for (int u = 1; u <= maxCapsules; ++u)
            {
                const std::string uLetter  = FormatUnitLetterName(u);
                const bool        isPlaced = (placedUnits.count(u) > 0);
                const bool        isPwr    = (powerUnits.count(u) > 0);
                const std::string btnLbl   = "Unit " + uLetter;

                auto* btn = new MacToolbarButton(
                    m_unitCapsulesPanel, wxID_ANY, wxString::FromUTF8(btnLbl),
                    MacIconId::None, MacButtonVariant::Capsule);
                btn->SetMinHeightDip(23);
                btn->SetFlexibleWidth(false);
                btn->SetBackgroundColour(c.cardBg);
                btn->SetActive(u == activeUnit);
                if (!isPlaced)
                {
                    btn->SetStatusDot(true, false);
                }
                std::string tip = "切换当前选中符号为 " + btnLbl;
                if (isPwr) tip += "（供电单元）";
                if (!isPlaced) tip += " · 当前原理图尚未放置此单元";
                btn->SetToolTip(wxString::FromUTF8(tip));
                btn->ApplyTheme(m_dark);
                btn->Bind(wxEVT_BUTTON, [this, u](wxCommandEvent&) {
                    if (u != m_state.value("unit", 1))
                        commitPatch({{"unit", u}});
                });
                m_unitCapsulesSizer->Add(btn, 0, wxRIGHT | wxBOTTOM, FromDIP(4));
            }
            m_unitCapsulesPanel->Layout();
            m_unitCapsulesPanel->Thaw();

            if (m_missingUnitAlertCard && m_missingUnitAlertLbl)
            {
                if (!missingUnits.empty())
                {
                    m_nextMissingUnitToPlace = !missingPowerUnits.empty() ? missingPowerUnits.front() : missingUnits.front();
                    std::string alertTxt;
                    if (!missingPowerUnits.empty())
                    {
                        const std::string pwrName = "Unit " + FormatUnitLetterName(missingPowerUnits.front());
                        if (missingUnits.size() == 1)
                            alertTxt = "⚠ 尚有未放置单元 (如供电单元 " + pwrName + ")";
                        else
                            alertTxt = "⚠ 尚有未放置单元 (如供电单元 " + pwrName + " 等 " + std::to_string(missingUnits.size()) + " 个)";
                    }
                    else
                    {
                        std::string listStr;
                        for (std::size_t i = 0; i < missingUnits.size() && i < 3; ++i)
                        {
                            if (!listStr.empty()) listStr += " / ";
                            listStr += "Unit " + FormatUnitLetterName(missingUnits[i]);
                        }
                        if (missingUnits.size() > 3)
                            listStr += " 等 " + std::to_string(missingUnits.size()) + " 个";
                        alertTxt = "⚠ 尚有未放置单元 (" + listStr + ")";
                    }
                    m_missingUnitAlertLbl->SetLabel(wxString::FromUTF8(alertTxt));
                    m_missingUnitAlertLbl->SetToolTip(wxString::FromUTF8(alertTxt));
                    if (m_placeMissingUnitBtn)
                    {
                        const std::string targetLbl = "Unit " + FormatUnitLetterName(m_nextMissingUnitToPlace);
                        m_placeMissingUnitBtn->SetToolTip(
                            wxString::FromUTF8("立即在原理图画布放置缺失的 " + targetLbl + "（自动继承同一位号与物料参数）"));
                    }
                    applyMissingUnitAlertTheme();
                    m_missingUnitAlertCard->Show(true);
                    m_missingUnitAlertCard->Layout();
                }
                else
                {
                    m_nextMissingUnitToPlace = 0;
                    m_missingUnitAlertCard->Hide();
                }
            }
        }

        m_multiUnitPanel->Show(true);
        if (changed)
        {
            m_multiUnitPanel->Layout();
            if (m_generalPanel) m_generalPanel->Layout();
        }
        return changed;
    }

    void triggerPlaceMissingUnit()
    {
        if (!m_ownerPlayer || m_isPcb) return;
        const nlohmann::json req = {
            {"uuid", m_state.value("uuid", std::string())},
            {"unit", m_nextMissingUnitToPlace},
        };
        std::string payload = "LIXTEEN_PLACE_MISSING_UNIT:" + req.dump();
        m_ownerPlayer->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_ownerPlayer);
    }

    void promptSwapSchematicFootprint()
    {
        if (!m_host) return;
        lixteen::library::PartsDatabase::SetGlobalActiveInstance(&m_host->GetPartsDatabase());
        const std::string curFp = m_state.value("footprint", std::string());
        std::string       chosen;
        bool              fallback = false;
        if (m_host->ShowFootprintPickerModal(this, curFp, buildFootprintPickerContextJson(), chosen, &fallback) &&
            !chosen.empty())
        {
            const std::string prov    = m_host->ProvisionDatabaseFootprintForActiveProject(chosen);
            const std::string finalFp = prov.empty() ? chosen : prov;
            commitPatch({{"footprint", finalFp}});
        }
        else if (fallback && m_ownerPlayer)
        {
            m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.assignFootprints", true);
        }
    }

    void promptSwapPcbFootprint()
    {
        if (!m_host) return;
        const std::string curFp = m_state.value("footprint", std::string());
        std::string       chosen;
        bool              fallback = false;
        if (m_host->ShowFootprintPickerModal(this, curFp, buildFootprintPickerContextJson(), chosen, &fallback) &&
            !chosen.empty())
        {
            const std::string prov    = m_host->ProvisionDatabaseFootprintForActiveProject(chosen);
            const std::string finalFp = prov.empty() ? chosen : prov;
            commitPatch({{"exchange_footprint", finalFp}});
        }
        else if (fallback)
        {
            m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.changeFootprint", true);
        }
    }

    LIXTEEN_WORKBENCH_HOST*   m_host            = nullptr;
    KIWAY_PLAYER*             m_ownerPlayer     = nullptr;
    bool                      m_dark            = true;
    bool                      m_isPcb           = false;
    bool                      m_imperial        = false;
    bool                      m_syncing         = false;
    int                       m_subTabIdx       = 0;  // 0=Streamlined, 1=PCB Params / Sch Pins, 2=Native, 3=Sch Params
    int                       m_paramFilterMode = 0;
    nlohmann::json            m_state;
    std::string               m_lastFpPreviewSig;
    std::string               m_lastSymPreviewSig;
    std::string               m_selectedPinNum;
    std::vector<PcbPinVerifyRow> m_pcbPinRows;
    std::string               m_lastFieldsSig;
    std::string               m_lastPinsSig;
    nlohmann::json            m_pendingFields;
    std::string               m_pendingFieldsSig;
    bool                      m_pendingFieldsDirty = false;
    nlohmann::json            m_pendingPins;
    std::string               m_pendingPinsSig;
    bool                      m_pendingPinsDirty   = false;
    std::function<void(bool)> m_onWantNativeMode;

    SequoiaInspectorHeader* m_header          = nullptr;
    wxPanel*                m_returnBar       = nullptr;
    MacToolbarButton*       m_returnBtn       = nullptr;
    wxStaticText*           m_subViewLbl      = nullptr;
    wxScrolledWindow*       m_scroll          = nullptr;
    wxPanel*                m_generalPanel    = nullptr;
    wxPanel*                m_paramsTabPanel  = nullptr;
    wxPanel*                m_pinsTabPanel    = nullptr;
    wxPanel*                m_schFpBlock             = nullptr;
    wxPanel*                m_multiUnitPanel         = nullptr;
    wxPanel*                m_unitCapsulesPanel      = nullptr;
    wxWrapSizer*            m_unitCapsulesSizer      = nullptr;
    MacCardPanel*           m_missingUnitAlertCard   = nullptr;
    wxStaticText*           m_missingUnitAlertLbl    = nullptr;
    MacToolbarButton*       m_placeMissingUnitBtn    = nullptr;
    std::string             m_lastMultiUnitSig;
    int                     m_nextMissingUnitToPlace = 0;
    wxPanel*                m_paramsContainer = nullptr;
    wxBoxSizer*             m_paramsSizer     = nullptr;
    wxPanel*                m_pinsPanel       = nullptr;
    wxBoxSizer*             m_pinsSizer       = nullptr;
    wxPanel*                m_pcbPinHdrPanel   = nullptr;
    PcbPinVerifyVList*      m_pcbPinVList      = nullptr;

    wxStaticText*           m_unitLbl         = nullptr;
    wxStaticText*           m_areaLbl         = nullptr;
    wxStaticText*           m_fpLibLbl        = nullptr;
    wxStaticText*           m_schLinkLbl      = nullptr;
    wxStaticText*           m_schUnitLbl      = nullptr;
    wxStaticText*           m_schLibLbl       = nullptr;
    wxStaticText*           m_dnpHintLbl      = nullptr;
    wxStaticText*           m_pcbSymTitleLbl  = nullptr;
    wxStaticText*           m_pcbSymUnitLbl   = nullptr;

    RoundedInputBox         m_xInput;
    RoundedInputBox         m_yInput;
    RoundedInputBox         m_rotInput;
    RoundedInputBox         m_refInput;
    RoundedInputBox         m_valInput;
    RoundedInputBox         m_fpInput;
    RoundedInputBox         m_descInput;
    RoundedInputBox         m_pcbPinFilter;

    MiniVectorToggleIcon*   m_refEye          = nullptr;
    MiniVectorToggleIcon*   m_valEye          = nullptr;
    MiniVectorToggleIcon*   m_fpEye           = nullptr;
    MiniVectorToggleIcon*   m_pcbLockIcon     = nullptr;

    MountStateToggleBtn*    m_mountNormalBtn  = nullptr;
    MountStateToggleBtn*    m_mountDnpBtn     = nullptr;

    MacSegmentedControl*    m_layerSeg        = nullptr;
    MacSegmentedControl*    m_schRotSeg       = nullptr;
    MacToolbarButton*       m_schMirrorBtn    = nullptr;
    MacToolbarButton*       m_schNoSimBtn     = nullptr;
    FootprintPreviewCanvas* m_fpCanvas        = nullptr;
    PartSymbolPreviewCanvas* m_symCanvas      = nullptr;

    std::vector<InspectorSectionHeader*>       m_secHeaders;
    std::vector<MacCardPanel*>                 m_sectionCards;
    std::vector<std::pair<wxStaticText*, int>> m_formLabels;
    std::vector<wxStaticText*>                 m_valueLabels;
    std::vector<RoundedInputBox>               m_allInputs;
    std::vector<MiniVectorToggleIcon*>         m_iconToggles;
    std::vector<MacSegmentedControl*>          m_innerSegs;
    std::vector<MacToolbarButton*>             m_innerBtns;
    std::vector<InlineCommonAttrRow>           m_commonAttrs;
};

}  // namespace

LIXTEEN_COMPONENT_INSPECTOR_PANEL* CreateComponentInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode)
{
    return new ComponentInspectorPanelImpl(aParent, aHost, aOwnerPlayer, std::move(aOnWantNativeMode));
}

}  // namespace lixteen::wb
