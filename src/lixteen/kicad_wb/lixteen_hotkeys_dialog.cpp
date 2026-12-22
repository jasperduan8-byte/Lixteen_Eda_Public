#include "kicad_wb/lixteen_hotkeys_dialog.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/str.h"

#include <hotkeys_basic.h>
#include <tool/tool_action.h>
#include <wildcards_and_files_ext.h>

#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_set>

namespace lixteen::wb
{

namespace
{

using lixteen::util::TrimAscii;
using lixteen::wb::SafeUtf8;
inline std::string LowerAscii(std::string_view aText) { return lixteen::util::ToLowerAscii(aText); }

std::vector<std::string> SplitLowerTokens(std::string_view aQuery)
{
    std::vector<std::string> tokens;
    std::istringstream iss(LowerAscii(aQuery));
    std::string tok;
    while (iss >> tok)
    {
        tokens.push_back(std::move(tok));
    }
    return tokens;
}

struct HotkeySynonymGroup
{
    const char*              suggest_label;
    std::vector<const char*> terms;
};

const std::vector<HotkeySynonymGroup>& EdaHotkeySynonymGroups()
{
    static const std::vector<HotkeySynonymGroup> kGroups = {
        {"布线 / 连线", {"布线", "走线", "拉线", "连线", "导线", "画线", "交互布线", "route", "wire", "track", "trace", "bx", "zx", "lx"}},
        {"过孔 / 换层", {"过孔", "打孔", "换层", "盲孔", "埋孔", "缝合孔", "屏蔽孔", "via", "stitch", "layer", "dk", "gk", "hc"}},
        {"覆铜 / 铺铜", {"覆铜", "铺铜", "灌铜", "铜皮", "挖铜", "禁布", "切分", "修边", "zone", "pour", "copper", "polygon", "keepout", "ft", "pt", "gt"}},
        {"差分 / 等长", {"差分", "等长", "蛇形", "绕线", "调谐", "偏斜", "阻抗", "diff", "pair", "length", "meander", "tune", "skew", "xsignal", "dc", "cf", "sx"}},
        {"测量 / 尺寸", {"测量", "测距", "量距离", "尺子", "标尺", "尺寸", "标注", "measure", "ruler", "dimension", "dim", "cl", "cj", "cc"}},
        {"旋转 / 翻转", {"旋转", "转", "90", "翻转", "镜像", "翻面", "背面", "rotate", "flip", "mirror", "xz", "fz", "jx"}},
        {"移动 / 拖动", {"移动", "拖动", "平移", "坐标", "定位", "move", "drag", "ix", "iy", "mx", "my", "yd", "td"}},
        {"对齐 / 均分", {"对齐", "左对齐", "右对齐", "顶对齐", "底对齐", "居中", "均分", "间距", "排列", "聚拢", "align", "distribute", "dq", "jf"}},
        {"查找 / 跳转", {"查找", "搜索", "找", "跳转", "高亮", "定位", "飞线", "跨页", "find", "search", "jump", "highlight", "probe", "ratsnest", "cz", "tz", "gl"}},
        {"网络 / 标号", {"网络", "标号", "标签", "电源", "接地", "地", "端口", "总线", "net", "label", "power", "gnd", "vcc", "bus", "port", "wl", "bh", "dy"}},
        {"器件 / 封装", {"器件", "元器件", "放件", "放置", "符号", "封装", "换料", "替换", "焊盘", "place", "symbol", "footprint", "part", "swap", "pad", "fj", "qj", "fz", "hl"}},
        {"同步 / 检查", {"同步", "更新", "检查", "规则", "报错", "审查", "eco", "sync", "update", "drc", "erc", "check", "rule", "ai", "tb", "jc", "gz"}},
        {"删除 / 拆线", {"删除", "移除", "擦除", "拆线", "剪断", "清空", "delete", "remove", "ripup", "cut", "clear", "sc", "cx"}},
        {"视图 / 缩放", {"视图", "缩放", "放大", "缩小", "全图", "适配", "大十字", "单层", "3d", "zoom", "fit", "crosshair", "contrast", "view", "st", "sf", "dsz"}},
        {"导出 / 制板", {"导出", "制板", "打样", "贴片", "拼板", "gerber", "bom", "cpl", "pdf", "dxf", "step", "panel", "fab", "export", "dc", "zb"}},
        {"编号 / 文本", {"编号", "位号", "文本", "文字", "注释", "图幅", "页", "annotate", "ref", "text", "sheet", "page", "bh", "wb"}},
        {"复制 / 粘贴", {"复制", "粘贴", "克隆", "格式刷", "撤销", "重做", "copy", "paste", "clone", "undo", "redo", "fz", "zt"}},
    };
    return kGroups;
}

std::vector<uint32_t> DecodeUtf8Codepoints(std::string_view aUtf8)
{
    std::vector<uint32_t> cps;
    cps.reserve(aUtf8.size());
    size_t i = 0;
    while (i < aUtf8.size())
    {
        const unsigned char c = static_cast<unsigned char>(aUtf8[i]);
        if (c < 0x80)
        {
            cps.push_back(static_cast<uint32_t>(std::tolower(c)));
            ++i;
        }
        else if ((c & 0xE0) == 0xC0 && i + 1 < aUtf8.size())
        {
            cps.push_back(((c & 0x1F) << 6) | (static_cast<unsigned char>(aUtf8[i + 1]) & 0x3F));
            i += 2;
        }
        else if ((c & 0xF0) == 0xE0 && i + 2 < aUtf8.size())
        {
            cps.push_back(((c & 0x0F) << 12) |
                          ((static_cast<unsigned char>(aUtf8[i + 1]) & 0x3F) << 6) |
                          (static_cast<unsigned char>(aUtf8[i + 2]) & 0x3F));
            i += 3;
        }
        else if ((c & 0xF8) == 0xF0 && i + 3 < aUtf8.size())
        {
            cps.push_back(((c & 0x07) << 18) |
                          ((static_cast<unsigned char>(aUtf8[i + 1]) & 0x3F) << 12) |
                          ((static_cast<unsigned char>(aUtf8[i + 2]) & 0x3F) << 6) |
                          (static_cast<unsigned char>(aUtf8[i + 3]) & 0x3F));
            i += 4;
        }
        else
        {
            ++i;
        }
    }
    return cps;
}

bool IsSubsequenceCodepoints(const std::vector<uint32_t>& aNeedle, const std::vector<uint32_t>& aHay)
{
    if (aNeedle.empty() || aNeedle.size() > aHay.size())
        return false;
    size_t j = 0;
    for (uint32_t ch : aHay)
    {
        if (ch == aNeedle[j])
        {
            ++j;
            if (j == aNeedle.size())
                return true;
        }
    }
    return false;
}

bool IsAsciiAlphaNum(std::string_view aStr)
{
    if (aStr.empty()) return false;
    for (unsigned char c : aStr)
    {
        if (!std::isalnum(c))
            return false;
    }
    return true;
}

int EditDistanceLeq1(std::string_view a, std::string_view b)
{
    const size_t la = a.size(), lb = b.size();
    if (la > lb + 1 || lb > la + 1)
        return 2;
    size_t i = 0, j = 0;
    int    diff = 0;
    while (i < la && j < lb)
    {
        if (a[i] == b[j])
        {
            ++i;
            ++j;
        }
        else
        {
            if (++diff > 1) return 2;
            if (la > lb) ++i;
            else if (lb > la) ++j;
            else { ++i; ++j; }
        }
    }
    if (i < la || j < lb) ++diff;
    return diff;
}

bool HasFuzzyWordMatchAscii(std::string_view aToken, std::string_view aHayLower)
{
    if (aToken.size() < 4 || !IsAsciiAlphaNum(aToken))
        return false;
    size_t pos = 0;
    while (pos < aHayLower.size())
    {
        while (pos < aHayLower.size() && !std::isalnum(static_cast<unsigned char>(aHayLower[pos])))
            ++pos;
        size_t start = pos;
        while (pos < aHayLower.size() && std::isalnum(static_cast<unsigned char>(aHayLower[pos])))
            ++pos;
        if (pos > start)
        {
            const std::string_view word = aHayLower.substr(start, pos - start);
            if (word.size() >= 3 && EditDistanceLeq1(aToken, word) <= 1)
                return true;
        }
    }
    return false;
}

int ScoreTokenAgainstEntry(const std::string&            aToken,
                           const std::string&            aTitleLower,
                           const std::string&            aKeyLower,
                           const std::string&            aHaystackLower,
                           const std::vector<uint32_t>&  aTitleCps,
                           const std::vector<uint32_t>&  aHayCps)
{
    if (aTitleLower == aToken || aKeyLower == aToken)
        return 120;
    if (aTitleLower.rfind(aToken, 0) == 0)
        return 95;
    if (aTitleLower.find(aToken) != std::string::npos)
        return 80;
    if (aKeyLower.find(aToken) != std::string::npos)
        return 75;
    if (aHaystackLower.find(aToken) != std::string::npos)
        return 60;

    // 1. EDA semantic associative synonym & pinyin expansion
    for (const auto& grp : EdaHotkeySynonymGroups())
    {
        bool tokenHitsGroup = false;
        for (const char* term : grp.terms)
        {
            const std::string tl = LowerAscii(term);
            if (tl == aToken ||
                (aToken.size() >= 2 && (tl.find(aToken) != std::string::npos || aToken.find(tl) != std::string::npos)) ||
                (aToken.size() >= 4 && IsAsciiAlphaNum(aToken) && IsAsciiAlphaNum(tl) && EditDistanceLeq1(aToken, tl) <= 1))
            {
                tokenHitsGroup = true;
                break;
            }
        }
        if (tokenHitsGroup)
        {
            for (const char* term : grp.terms)
            {
                const std::string tl = LowerAscii(term);
                if (aTitleLower.find(tl) != std::string::npos)
                    return 52;
                if (aHaystackLower.find(tl) != std::string::npos)
                    return 42;
            }
        }
    }

    // 2. UTF-8 character subsequence fuzzy match (e.g., "对左" -> "左对齐", "布差" -> "布线差分")
    const auto tokCps = DecodeUtf8Codepoints(aToken);
    if (tokCps.size() >= 2)
    {
        if (IsSubsequenceCodepoints(tokCps, aTitleCps))
            return 38;
        if (IsSubsequenceCodepoints(tokCps, aHayCps))
            return 28;
    }

    // 3. Typo-tolerant 1-edit-distance ASCII fuzzy match (e.g., "roting" -> "route", "miror" -> "mirror")
    if (HasFuzzyWordMatchAscii(aToken, aHaystackLower))
        return 26;

    return 0;
}

std::string FormatKeycapDisplay(std::string_view aCanonical)
{
    if (aCanonical.empty())
    {
        return {};
    }
    std::string out;
    out.reserve(aCanonical.size() + 6);
    for (std::size_t i = 0; i < aCanonical.size(); ++i)
    {
        if (aCanonical[i] == '+' && i > 0 && i + 1 < aCanonical.size())
        {
            out += " + ";
        }
        else
        {
            out.push_back(aCanonical[i]);
        }
    }
    return out;
}

const char* ScopeLabelUtf8(workbench::HotkeyScope aScope)
{
    switch (aScope)
    {
    case workbench::HotkeyScope::Global:
        return "全局";
    case workbench::HotkeyScope::Schematic:
        return "原理图";
    case workbench::HotkeyScope::Pcb:
        return "PCB";
    case workbench::HotkeyScope::Footprint:
        return "封装";
    case workbench::HotkeyScope::Symbol:
        return "符号";
    }
    return "全局";
}

workbench::HotkeyScope ScopeFromKicadActionName(const std::string& aActionName)
{
    if (aActionName.rfind("eeschema.SymbolEditor.", 0) == 0)
    {
        return workbench::HotkeyScope::Symbol;
    }
    if (aActionName.rfind("pcbnew.ModuleEditor.", 0) == 0 ||
        aActionName.rfind("pcbnew.PadTool.", 0) == 0)
    {
        return workbench::HotkeyScope::Footprint;
    }
    if (aActionName.rfind("eeschema.", 0) == 0)
    {
        return workbench::HotkeyScope::Schematic;
    }
    if (aActionName.rfind("pcbnew.", 0) == 0 ||
        aActionName == "common.Control.show3DViewer")
    {
        return workbench::HotkeyScope::Pcb;
    }
    return workbench::HotkeyScope::Global;
}

MacIconId IconForEntry(workbench::HotkeyScope aScope, const std::string& aId)
{
    if (aId.find("rotate") != std::string::npos)
    {
        return MacIconId::Annotate;
    }
    if (aId.find("wire") != std::string::npos || aId.find("Wire") != std::string::npos)
    {
        return MacIconId::DrawWire;
    }
    if (aId.find("Route") != std::string::npos || aId.find("SingleTrack") != std::string::npos ||
        aId.find("route") != std::string::npos)
    {
        return MacIconId::RouteTrack;
    }
    if (aId.find("zone") != std::string::npos || aId.find("Zone") != std::string::npos)
    {
        return MacIconId::CopperZone;
    }
    if (aId.find("via") != std::string::npos || aId.find("Via") != std::string::npos)
    {
        return MacIconId::PlaceVia;
    }
    if (aId.find("find") != std::string::npos || aId.find("palette") != std::string::npos)
    {
        return MacIconId::SearchSpotlight;
    }
    if (aId.find("fab") != std::string::npos)
    {
        return MacIconId::FabPackage;
    }
    if (aId.find("ai") != std::string::npos)
    {
        return MacIconId::AiSparkles;
    }
    if (aScope == workbench::HotkeyScope::Schematic)
    {
        return MacIconId::Schematic;
    }
    if (aScope == workbench::HotkeyScope::Pcb)
    {
        return MacIconId::PcbBoard;
    }
    return MacIconId::CommandKey;
}

}  // namespace

class HotkeyListBox : public wxVListBox
{
public:
    explicit HotkeyListBox(LIXTEEN_HOTKEYS_DIALOG* aOwner, wxWindow* aParent) :
            wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_owner(aOwner)
    {
        const MacThemePalette pal = GetMacPalette(aOwner->m_dark);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);

        Bind(wxEVT_MOTION, &HotkeyListBox::onMouseMove, this);
        Bind(wxEVT_LEAVE_WINDOW, &HotkeyListBox::onMouseLeave, this);
        Bind(wxEVT_LEFT_DOWN, &HotkeyListBox::onLeftDown, this);
        Bind(wxEVT_LEFT_DCLICK, &HotkeyListBox::onLeftDClick, this);
        Bind(wxEVT_LISTBOX, &HotkeyListBox::onSelectionChanged, this);
    }

    void RefreshCount()
    {
        SetItemCount(m_owner ? m_owner->m_filteredIndices.size() : 0);
        m_hoverRow  = -1;
        m_hoverZone = HitZone::None;
        Refresh();
    }

    void ApplyTheme(bool aDark)
    {
        const MacThemePalette pal = GetMacPalette(aDark);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
        Refresh();
    }

protected:
    wxCoord OnMeasureItem(size_t) const override
    {
        return FromDIP(LixteenScaleUiDip(56));
    }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t) const override
    {
        const MacThemePalette pal = GetMacPalette(m_owner->m_dark);
        aDc.SetBrush(wxBrush(pal.surfaceBg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRectangle(aRect);
    }

    void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aItem) const override
    {
        if (!m_owner || aItem >= m_owner->m_filteredIndices.size())
        {
            return;
        }
        const size_t allIdx = m_owner->m_filteredIndices[aItem];
        if (allIdx >= m_owner->m_allItems.size())
        {
            return;
        }
        const auto&           entry     = m_owner->m_allItems[allIdx];
        const MacThemePalette pal       = GetMacPalette(m_owner->m_dark);
        const bool            selected  = (GetSelection() == static_cast<int>(aItem));
        const bool            hovered   = (m_hoverRow == static_cast<int>(aItem));
        const bool            recording = (m_owner->m_recordingAllIndex == static_cast<int>(allIdx));
        const bool            modified  = (entry.current_key != entry.default_key);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // Row rounded pill container
        if (recording || selected || hovered)
        {
            const wxRect pill(aRect.x + FromDIP(8), aRect.y + FromDIP(3),
                              aRect.width - FromDIP(16), aRect.height - FromDIP(6));
            wxColour fill = pal.btnHoverBg;
            wxColour bdr  = pal.btnHoverBg;
            if (recording)
            {
                fill = pal.accentSoftBg;
                bdr  = pal.accent;
            }
            else if (selected)
            {
                fill = pal.accentSoftBg;
                bdr  = pal.pillActiveBorder;
            }
            gc->SetBrush(gc->CreateBrush(wxBrush(fill)));
            if (recording || selected)
            {
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(bdr, 1.0)));
            }
            else
            {
                gc->SetPen(*wxTRANSPARENT_PEN);
            }
            gc->DrawRoundedRectangle(pill.x + 0.5, pill.y + 0.5,
                                     pill.width - 1.0, pill.height - 1.0,
                                     FromDIP(8));
        }

        // Bottom hairline
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        gc->StrokeLine(aRect.x + FromDIP(16), aRect.GetBottom() + 0.5,
                       aRect.GetRight() - FromDIP(16), aRect.GetBottom() + 0.5);

        // Compute right-aligned hit zones first
        wxRect keycapRc, resetRc, clearRc;
        computeRowRects(aRect, entry, recording, modified, &keycapRc, &resetRc, &clearRc);
        int leftRightBound = keycapRc.x - FromDIP(10);
        if (!clearRc.IsEmpty())
        {
            leftRightBound = std::min(leftRightBound, clearRc.x - FromDIP(8));
        }
        if (!resetRc.IsEmpty())
        {
            leftRightBound = std::min(leftRightBound, resetRc.x - FromDIP(8));
        }

        // Scope badge pill (left)
        double curX = aRect.x + FromDIP(18);
        {
            wxColour scopeBg = pal.accentSoftBg;
            wxColour scopeFg = pal.accentSoftFg;
            if (entry.scope == workbench::HotkeyScope::Schematic ||
                entry.scope == workbench::HotkeyScope::Symbol)
            {
                scopeBg = m_owner->m_dark ? wxColour(16, 62, 48) : wxColour(209, 250, 229);
                scopeFg = m_owner->m_dark ? wxColour(52, 211, 153) : wxColour(5, 150, 105);
            }
            else if (entry.scope == workbench::HotkeyScope::Footprint)
            {
                scopeBg = m_owner->m_dark ? wxColour(58, 38, 84) : wxColour(237, 233, 254);
                scopeFg = m_owner->m_dark ? wxColour(196, 181, 253) : wxColour(109, 40, 217);
            }
            else if (entry.scope == workbench::HotkeyScope::Global)
            {
                scopeBg = m_owner->m_dark ? wxColour(38, 42, 62) : wxColour(224, 231, 255);
                scopeFg = m_owner->m_dark ? wxColour(165, 180, 252) : wxColour(67, 56, 202);
            }

            const wxFont sf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_SEMIBOLD);
            const wxString scopeTxt = wxString::FromUTF8(ScopeLabelUtf8(entry.scope));
            double stw = 0.0, sth = 0.0;
            gc->SetFont(sf, scopeFg);
            gc->GetTextExtent(scopeTxt, &stw, &sth);

            const int sw = FromDIP(48);
            const int sh = FromDIP(20);
            const int sy = aRect.y + (aRect.height - sh) / 2;
            gc->SetBrush(gc->CreateBrush(wxBrush(scopeBg)));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(curX, sy, sw, sh, FromDIP(5));
            gc->DrawText(scopeTxt, curX + (sw - stw) * 0.5, sy + (sh - sth) * 0.5);
            curX += sw + FromDIP(10);
        }

        // Vector icon
        const double icSz = FromDIP(15);
        DrawMacVectorIcon(*gc, entry.icon, curX, aRect.y + (aRect.height - icSz) * 0.5, icSz,
                          (selected || recording) ? pal.accent : pal.textSecondary, 1.55);
        curX += icSz + FromDIP(10);

        // Modified dot + title + subtitle
        if (modified)
        {
            const double dotR = FromDIP(3);
            gc->SetBrush(gc->CreateBrush(wxBrush(pal.accent)));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawEllipse(curX, aRect.y + FromDIP(10) - dotR, dotR * 2.0, dotR * 2.0);
            curX += dotR * 2.0 + FromDIP(6);
        }

        const int textAvailW = std::max(FromDIP(60), leftRightBound - static_cast<int>(curX));

        wxFont tf = GetFont();
        tf.SetWeight(wxFONTWEIGHT_SEMIBOLD);
        const wxString titleTxt = wxControl::Ellipsize(
            wxString::FromUTF8(entry.title), aDc, wxELLIPSIZE_END, textAvailW);
        gc->SetFont(tf, pal.textPrimary);
        double ttw = 0.0, tth = 0.0;
        gc->GetTextExtent(titleTxt, &ttw, &tth);
        gc->DrawText(titleTxt, curX, aRect.y + FromDIP(6));

        std::string subStr = entry.description;
        if (modified)
        {
            const std::string defDisp = entry.default_key.empty()
                                            ? std::string("无")
                                            : FormatKeycapDisplay(entry.default_key);
            subStr = "已自定义（默认: " + defDisp + "） · " + subStr;
        }
        const wxFont df = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        const wxString subTxt = wxControl::Ellipsize(
            wxString::FromUTF8(subStr), aDc, wxELLIPSIZE_END, textAvailW);
        gc->SetFont(df, pal.textSecondary);
        gc->DrawText(subTxt, curX, aRect.y + FromDIP(6) + tth + FromDIP(3));

        // Micro action pills: [↺ 默认] and [✕]
        if (!resetRc.IsEmpty())
        {
            const bool h = hovered && (m_hoverZone == HitZone::ResetOne);
            const wxFont bf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
            const wxString txt = wxString::FromUTF8("↺ 默认");
            double bw = 0.0, bh = 0.0;
            gc->SetFont(bf, h ? pal.accentSoftFg : pal.textSecondary);
            gc->GetTextExtent(txt, &bw, &bh);
            gc->SetBrush(gc->CreateBrush(wxBrush(h ? pal.accentSoftBg : pal.btnCapsuleBg)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(h ? pal.accent : pal.hairline, 1.0)));
            gc->DrawRoundedRectangle(resetRc.x + 0.5, resetRc.y + 0.5,
                                     resetRc.width - 1.0, resetRc.height - 1.0, FromDIP(6));
            gc->DrawText(txt, resetRc.x + (resetRc.width - bw) * 0.5,
                         resetRc.y + (resetRc.height - bh) * 0.5);
        }

        if (!clearRc.IsEmpty())
        {
            const bool h = hovered && (m_hoverZone == HitZone::ClearOne);
            const wxFont bf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
            const wxString txt = wxString::FromUTF8("✕");
            double bw = 0.0, bh = 0.0;
            gc->SetFont(bf, h ? pal.statusAmber : pal.textSecondary);
            gc->GetTextExtent(txt, &bw, &bh);
            gc->SetBrush(gc->CreateBrush(wxBrush(h ? pal.btnPressBg : pal.btnCapsuleBg)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(h ? pal.statusAmber : pal.hairline, 1.0)));
            gc->DrawRoundedRectangle(clearRc.x + 0.5, clearRc.y + 0.5,
                                     clearRc.width - 1.0, clearRc.height - 1.0, FromDIP(6));
            gc->DrawText(txt, clearRc.x + (clearRc.width - bw) * 0.5,
                         clearRc.y + (clearRc.height - bh) * 0.5);
        }

        // Interactive Keycap Pill
        {
            const bool keycapHover = hovered && (m_hoverZone == HitZone::Keycap);
            wxString capLabel;
            if (recording)
            {
                if (!m_owner->m_recordingModPreview.empty())
                {
                    capLabel = wxString::FromUTF8("● " + m_owner->m_recordingModPreview + "…");
                }
                else
                {
                    capLabel = wxString::FromUTF8("● 请直接按键… (Esc 取消)");
                }
            }
            else if (!entry.current_key.empty())
            {
                capLabel = wxString::FromUTF8(FormatKeycapDisplay(entry.current_key));
            }
            else
            {
                capLabel = wxString::FromUTF8("点击设键");
            }

            wxColour capBg  = pal.btnCapsuleBg;
            wxColour capBdr = pal.btnCapsuleBorder;
            wxColour capFg  = entry.current_key.empty() ? pal.textSecondary : pal.textPrimary;

            if (recording)
            {
                capBg  = pal.accentSoftBg;
                capBdr = pal.accent;
                capFg  = pal.accentSoftFg;
            }
            else if (keycapHover)
            {
                capBg  = pal.btnHoverBg;
                capBdr = pal.accent;
                capFg  = pal.accentSoftFg;
            }
            else if (modified && !entry.current_key.empty())
            {
                capBg  = pal.accentSoftBg;
                capBdr = pal.pillActiveBorder;
                capFg  = pal.accentSoftFg;
            }

            const wxFont kf = LixteenMakeRoleFont(
                LIXTEEN_FONT_ROLE::CONTROL,
                (recording || !entry.current_key.empty()) ? wxFONTWEIGHT_SEMIBOLD : wxFONTWEIGHT_NORMAL);
            double kw = 0.0, kh = 0.0;
            gc->SetFont(kf, capFg);
            gc->GetTextExtent(capLabel, &kw, &kh);

            gc->SetBrush(gc->CreateBrush(wxBrush(capBg)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(capBdr, recording ? 1.5 : 1.0)));
            gc->DrawRoundedRectangle(keycapRc.x + 0.5, keycapRc.y + 0.5,
                                     keycapRc.width - 1.0, keycapRc.height - 1.0, FromDIP(7));
            gc->DrawText(capLabel,
                         keycapRc.x + (keycapRc.width - kw) * 0.5,
                         keycapRc.y + (keycapRc.height - kh) * 0.5);
        }
    }

private:
    enum class HitZone
    {
        None = 0,
        Keycap,
        ClearOne,
        ResetOne
    };

    void computeRowRects(const wxRect& aRect,
                         const LIXTEEN_HOTKEYS_DIALOG::HotkeyItemEntry& aEntry,
                         bool aRecording,
                         bool aModified,
                         wxRect* aOutKeycap,
                         wxRect* aOutReset,
                         wxRect* aOutClear) const
    {
        const int capH = FromDIP(26);
        const int capY = aRect.y + (aRect.height - capH) / 2;

        std::string capText;
        if (aRecording)
        {
            capText = !m_owner->m_recordingModPreview.empty()
                          ? ("● " + m_owner->m_recordingModPreview + "…")
                          : "● 请直接按键… (Esc 取消)";
        }
        else if (!aEntry.current_key.empty())
        {
            capText = FormatKeycapDisplay(aEntry.current_key);
        }
        else
        {
            capText = "点击设键";
        }

        const wxFont kf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD);
        int tw = 0, th = 0;
        GetTextExtent(wxString::FromUTF8(capText), &tw, &th, nullptr, nullptr, &kf);

        const int capW = std::max(FromDIP(aRecording ? 168 : 96), tw + FromDIP(24));
        const int capX = aRect.GetRight() - FromDIP(16) - capW;
        if (aOutKeycap)
        {
            *aOutKeycap = wxRect(capX, capY, capW, capH);
        }

        const bool showMicros =
            !aRecording &&
            ((GetSelection() >= 0 && GetSelection() < static_cast<int>(m_owner->m_filteredIndices.size()) &&
              m_owner->m_filteredIndices[static_cast<size_t>(GetSelection())] ==
                  static_cast<size_t>(&aEntry - m_owner->m_allItems.data())) ||
             (m_hoverRow >= 0 && m_hoverRow < static_cast<int>(m_owner->m_filteredIndices.size()) &&
              m_owner->m_filteredIndices[static_cast<size_t>(m_hoverRow)] ==
                  static_cast<size_t>(&aEntry - m_owner->m_allItems.data())));

        int microRight = capX - FromDIP(8);
        if (aOutClear)
        {
            *aOutClear = wxRect();
        }
        if (aOutReset)
        {
            *aOutReset = wxRect();
        }

        if (showMicros && !aEntry.current_key.empty() && aOutClear)
        {
            const int cw = FromDIP(24);
            const int ch = FromDIP(24);
            *aOutClear   = wxRect(microRight - cw, aRect.y + (aRect.height - ch) / 2, cw, ch);
            microRight   = aOutClear->x - FromDIP(6);
        }
        if (showMicros && aModified && aOutReset)
        {
            const int rw = FromDIP(52);
            const int rh = FromDIP(24);
            *aOutReset   = wxRect(microRight - rw, aRect.y + (aRect.height - rh) / 2, rw, rh);
        }
    }

    HitZone hitTestRow(const wxPoint& aPos, int aRow) const
    {
        if (!m_owner || aRow < 0 || static_cast<size_t>(aRow) >= m_owner->m_filteredIndices.size())
        {
            return HitZone::None;
        }
        const size_t allIdx = m_owner->m_filteredIndices[static_cast<size_t>(aRow)];
        if (allIdx >= m_owner->m_allItems.size())
        {
            return HitZone::None;
        }
        const auto&  entry     = m_owner->m_allItems[allIdx];
        const bool   recording = (m_owner->m_recordingAllIndex == static_cast<int>(allIdx));
        const bool   modified  = (entry.current_key != entry.default_key);
        const wxRect rowRc     = GetItemRect(static_cast<size_t>(aRow));

        wxRect keycapRc, resetRc, clearRc;
        computeRowRects(rowRc, entry, recording, modified, &keycapRc, &resetRc, &clearRc);
        if (!keycapRc.IsEmpty() && keycapRc.Contains(aPos))
        {
            return HitZone::Keycap;
        }
        if (!clearRc.IsEmpty() && clearRc.Contains(aPos))
        {
            return HitZone::ClearOne;
        }
        if (!resetRc.IsEmpty() && resetRc.Contains(aPos))
        {
            return HitZone::ResetOne;
        }
        return HitZone::None;
    }

    void onMouseMove(wxMouseEvent& aEvent)
    {
        const int     row  = VirtualHitTest(aEvent.GetPosition().y);
        const HitZone zone = hitTestRow(aEvent.GetPosition(), row);
        if (m_hoverRow != row || m_hoverZone != zone)
        {
            m_hoverRow  = row;
            m_hoverZone = zone;
            SetCursor(zone != HitZone::None ? wxCursor(wxCURSOR_HAND) : wxCursor(wxCURSOR_ARROW));
            if (zone == HitZone::Keycap)
            {
                SetToolTip(wxString::FromUTF8("点击直接按下新快捷键进行录制"));
            }
            else if (zone == HitZone::ClearOne)
            {
                SetToolTip(wxString::FromUTF8("清除此功能的快捷键绑定"));
            }
            else if (zone == HitZone::ResetOne)
            {
                SetToolTip(wxString::FromUTF8("恢复此功能为当前方案默认快捷键"));
            }
            else
            {
                UnsetToolTip();
            }
            Refresh();
        }
        aEvent.Skip();
    }

    void onMouseLeave(wxMouseEvent& aEvent)
    {
        if (m_hoverRow != -1 || m_hoverZone != HitZone::None)
        {
            m_hoverRow  = -1;
            m_hoverZone = HitZone::None;
            SetCursor(wxCursor(wxCURSOR_ARROW));
            Refresh();
        }
        aEvent.Skip();
    }

    void onLeftDown(wxMouseEvent& aEvent)
    {
        if (!m_owner)
        {
            aEvent.Skip();
            return;
        }
        const int row = VirtualHitTest(aEvent.GetPosition().y);
        if (row < 0 || static_cast<size_t>(row) >= m_owner->m_filteredIndices.size())
        {
            aEvent.Skip();
            return;
        }

        const int prevHoverRow = m_hoverRow;
        m_hoverRow             = row;
        const HitZone zone     = hitTestRow(aEvent.GetPosition(), row);
        m_hoverRow             = prevHoverRow;

        SetSelection(row);
        SetFocus();

        if (zone == HitZone::Keycap)
        {
            m_owner->StartRecordingVisibleRow(row);
            return;
        }
        if (zone == HitZone::ClearOne)
        {
            m_owner->clearRowByVisibleIndex(row);
            return;
        }
        if (zone == HitZone::ResetOne)
        {
            m_owner->resetRowByVisibleIndex(row);
            return;
        }

        if (m_owner->m_recordingAllIndex >= 0)
        {
            m_owner->stopRecording();
        }
        Refresh();
    }

    void onLeftDClick(wxMouseEvent& aEvent)
    {
        if (!m_owner)
        {
            aEvent.Skip();
            return;
        }
        const int row = VirtualHitTest(aEvent.GetPosition().y);
        if (row >= 0 && static_cast<size_t>(row) < m_owner->m_filteredIndices.size())
        {
            SetSelection(row);
            SetFocus();
            m_owner->StartRecordingVisibleRow(row);
        }
    }

    void onSelectionChanged(wxCommandEvent&)
    {
        Refresh();
    }

    LIXTEEN_HOTKEYS_DIALOG* m_owner     = nullptr;
    int                     m_hoverRow  = -1;
    HitZone                 m_hoverZone = HitZone::None;
};

LIXTEEN_HOTKEYS_DIALOG::LIXTEEN_HOTKEYS_DIALOG(wxWindow* aParent,
                                               LIXTEEN_WORKBENCH_HOST* aHost,
                                               const std::string& aInitialCategory) :
        wxDialog(aParent, wxID_ANY, wxString::FromUTF8("快捷键中心"),
                 wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN),
        m_host(aHost),
        m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
{

    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header row
    {
        auto* headerRow = new wxBoxSizer(wxHORIZONTAL);
        auto* titleCol  = new wxBoxSizer(wxVERTICAL);

        m_titleLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("快捷键中心"));
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
        titleCol->Add(m_titleLbl, 0, wxBOTTOM, FromDIP(2));

        m_hintLbl = new wxStaticText(
            this, wxID_ANY,
            wxString::FromUTF8("点击右侧键帽直接按键即可修改 · Esc 取消 · Backspace 清除"),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_hintLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        titleCol->Add(m_hintLbl, 0, wxEXPAND | wxTOP, FromDIP(3));
        headerRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_modifiedBadge = new MacStatusBadge(this, wxString::FromUTF8("默认快捷键"),
                                             MacBadgeTone::Neutral, true);
        headerRow->Add(m_modifiedBadge, 0, wxALIGN_CENTER_VERTICAL);

        root->Add(headerRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(16));
    }

    // 2. Search capsule + [⌨ 按键查功能]
    {
        auto* searchRow = new wxBoxSizer(wxHORIZONTAL);

        m_searchCard = new MacCardPanel(this, 8);
        auto* scSizer = new wxBoxSizer(wxHORIZONTAL);
        auto* scIcon  = new MacSearchIcon(m_searchCard, m_dark, 14, 1.6);
        m_searchIconCtrl = scIcon;
        scSizer->Add(scIcon, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));

        m_searchCtrl = new wxTextCtrl(m_searchCard, wxID_ANY, wxEmptyString,
                                      wxDefaultPosition, wxDefaultSize,
                                      wxBORDER_NONE | wxTE_PROCESS_ENTER);
        m_searchCtrl->SetHint(
            wxString::FromUTF8("支持模糊与联想搜索：名称 / 拼音首字母 / 同义词 / 快捷键（如 布线 / 拉线 / bx / 铺铜 / F8）..."));
        scSizer->Add(m_searchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));

        m_searchClearBtn = new MacToolbarButton(
            m_searchCard, wxID_ANY, wxString::FromUTF8("✕"),
            MacIconId::None, MacButtonVariant::Ghost);
        m_searchClearBtn->SetMinHeightDip(22);
        m_searchClearBtn->Hide();
        scSizer->Add(m_searchClearBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_searchCard->SetSizer(scSizer);
        m_searchCard->SetMinSize(wxSize(-1, FromDIP(34)));
        searchRow->Add(m_searchCard, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_keyLookupBtn = new MacToolbarButton(
            this, wxID_ANY, wxString::FromUTF8("按键查功能"),
            MacIconId::CommandKey, MacButtonVariant::Capsule);
        m_keyLookupBtn->SetMinHeightDip(34);
        m_keyLookupBtn->SetToolTip(wxString::FromUTF8("按下任意键反向检索绑定该键的所有命令"));
        searchRow->Add(m_keyLookupBtn, 0, wxALIGN_CENTER_VERTICAL);

        root->Add(searchRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        // 2b. Dynamic Associative Suggestion Chips Row (shown when user searches)
        m_suggestPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
        m_suggestSizer = new wxBoxSizer(wxHORIZONTAL);
        m_suggestPanel->SetSizer(m_suggestSizer);
        m_suggestPanel->Hide();
        root->Add(m_suggestPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
    }

    // 3. Category tabs (6 compact scopes)
    {
        m_catSeg = new MacSegmentedControl(
            this, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("常用核心"),
                 wxString::FromUTF8("高频工作台、原理图与 PCB 核心快捷键")},
                {MacIconId::CommandKey, wxString::FromUTF8("全局工作台"),
                 wxString::FromUTF8("查找、ECO 同步、ERC/DRC、AI 与多项目工作台快捷键")},
                {MacIconId::Schematic, wxString::FromUTF8("原理图"),
                 wxString::FromUTF8("原理图绘制与符号编辑器快捷键")},
                {MacIconId::PcbBoard, wxString::FromUTF8("PCB 设计"),
                 wxString::FromUTF8("PCB 交互布线、铺铜、规则与 3D 视图快捷键")},
                {MacIconId::Annotate, wxString::FromUTF8("已修改"),
                 wxString::FromUTF8("仅显示相对当前默认方案已自定义改动的快捷键")},
                {MacIconId::LayersStack, wxString::FromUTF8("全部命令"),
                 wxString::FromUTF8("浏览并自定义全部底层原理图/PCB 工具命令快捷键")},
            });
        m_catSeg->SetSegmentMetricsDip(72, 28);
        m_catSeg->SetOnChanged([this](int aIdx)
        {
            stopRecording();
            m_activeTab = static_cast<CategoryTab>(std::clamp(aIdx, 0, 5));
            rebuildFilteredList();
        });
        root->Add(m_catSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    }

    // 4. Inline conflict banner (hidden unless a key conflict occurs)
    {
        m_conflictCard = new MacCardPanel(this, 8);
        auto* cSizer   = new wxBoxSizer(wxHORIZONTAL);
        m_conflictLabel = new wxStaticText(m_conflictCard, wxID_ANY, wxEmptyString);
        cSizer->Add(m_conflictLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(12));

        m_conflictReplaceBtn = new MacToolbarButton(
            m_conflictCard, wxID_ANY, wxString::FromUTF8("替换并解绑旧项"),
            MacIconId::None, MacButtonVariant::PrimaryAccent);
        m_conflictReplaceBtn->SetUseParentBg(true);
        m_conflictReplaceBtn->SetMinHeightDip(26);
        m_conflictReplaceBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { AcceptConflictReplace(); });
        cSizer->Add(m_conflictReplaceBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_conflictSwapBtn = new MacToolbarButton(
            m_conflictCard, wxID_ANY, wxString::FromUTF8("互换按键"),
            MacIconId::None, MacButtonVariant::Capsule);
        m_conflictSwapBtn->SetUseParentBg(true);
        m_conflictSwapBtn->SetMinHeightDip(26);
        m_conflictSwapBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { AcceptConflictSwap(); });
        cSizer->Add(m_conflictSwapBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_conflictCancelBtn = new MacToolbarButton(
            m_conflictCard, wxID_ANY, wxString::FromUTF8("取消"),
            MacIconId::None, MacButtonVariant::Ghost);
        m_conflictCancelBtn->SetUseParentBg(true);
        m_conflictCancelBtn->SetMinHeightDip(26);
        m_conflictCancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { CancelConflict(); });
        cSizer->Add(m_conflictCancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_conflictCard->SetSizer(cSizer);
        m_conflictCard->SetMinSize(wxSize(-1, FromDIP(40)));
        m_conflictCard->Hide();
        root->Add(m_conflictCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    }

    // 5. Hotkey virtual list inside rounded card
    {
        m_listCard = new MacCardPanel(this, 10);
        auto* lcSizer = new wxBoxSizer(wxVERTICAL);
        m_listBox     = new HotkeyListBox(this, m_listCard);
        lcSizer->Add(m_listBox, 1, wxEXPAND | wxALL, FromDIP(4));
        m_listCard->SetSizer(lcSizer);
        root->Add(m_listCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    }

    // 6. Footer action bar
    {
        auto* footRow = new wxBoxSizer(wxHORIZONTAL);

        m_statusLabel = new wxStaticText(this, wxID_ANY, wxEmptyString);
        footRow->Add(m_statusLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_importBtn = new MacToolbarButton(
            this, wxID_ANY, wxString::FromUTF8("导入方案..."),
            MacIconId::OpenFolder, MacButtonVariant::Capsule);
        m_importBtn->SetMinHeightDip(30);
        footRow->Add(m_importBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_exportBtn = new MacToolbarButton(
            this, wxID_ANY, wxString::FromUTF8("导出方案..."),
            MacIconId::Save, MacButtonVariant::Capsule);
        m_exportBtn->SetMinHeightDip(30);
        footRow->Add(m_exportBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_resetAllBtn = new MacToolbarButton(
            this, wxID_ANY, wxString::FromUTF8("恢复全部默认"),
            MacIconId::None, MacButtonVariant::DangerSoft);
        m_resetAllBtn->SetMinHeightDip(30);
        footRow->Add(m_resetAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_doneBtn = new MacToolbarButton(
            this, wxID_OK, wxString::FromUTF8("完成"),
            MacIconId::None, MacButtonVariant::PrimaryAccent);
        m_doneBtn->SetMinHeightDip(30);
        footRow->Add(m_doneBtn, 0, wxALIGN_CENTER_VERTICAL);

        root->Add(footRow, 0, wxEXPAND | wxALL, FromDIP(14));
    }

    SetSizer(root);
    FitAndClampDialogToDisplay(this, wxSize(880, 610), wxSize(760, 500));

    if (aInitialCategory == "schematic")
    {
        m_activeTab = CategoryTab::Schematic;
        m_catSeg->SetSelectedIndex(2);
    }
    else if (aInitialCategory == "pcb")
    {
        m_activeTab = CategoryTab::Pcb;
        m_catSeg->SetSelectedIndex(3);
    }
    else if (aInitialCategory == "global")
    {
        m_activeTab = CategoryTab::Global;
        m_catSeg->SetSelectedIndex(1);
    }

    reloadAllItems();
    rebuildFilteredList();
    applyTheme(m_dark);

    m_searchDebounceTimer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (!IsBeingDeleted())
            rebuildFilteredList();
    }, m_searchDebounceTimer.GetId());

    m_searchCtrl->Bind(wxEVT_TEXT, &LIXTEEN_HOTKEYS_DIALOG::onSearchText, this);
    m_searchClearBtn->Bind(wxEVT_BUTTON, &LIXTEEN_HOTKEYS_DIALOG::onSearchClear, this);
    m_keyLookupBtn->Bind(wxEVT_BUTTON, &LIXTEEN_HOTKEYS_DIALOG::onKeyLookupToggle, this);
    m_importBtn->Bind(wxEVT_BUTTON, &LIXTEEN_HOTKEYS_DIALOG::onImportClicked, this);
    m_exportBtn->Bind(wxEVT_BUTTON, &LIXTEEN_HOTKEYS_DIALOG::onExportClicked, this);
    m_resetAllBtn->Bind(wxEVT_BUTTON, &LIXTEEN_HOTKEYS_DIALOG::onResetAllClicked, this);
    m_doneBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });

    Bind(wxEVT_CHAR_HOOK, &LIXTEEN_HOTKEYS_DIALOG::onCharHook, this);
    Bind(wxEVT_KEY_UP, &LIXTEEN_HOTKEYS_DIALOG::onKeyUp, this);
}

LIXTEEN_HOTKEYS_DIALOG::~LIXTEEN_HOTKEYS_DIALOG()
{
    m_searchDebounceTimer.Stop();
    Unbind(wxEVT_CHAR_HOOK, &LIXTEEN_HOTKEYS_DIALOG::onCharHook, this);
    Unbind(wxEVT_KEY_UP, &LIXTEEN_HOTKEYS_DIALOG::onKeyUp, this);
}

void LIXTEEN_HOTKEYS_DIALOG::reloadAllItems()
{
    m_allItems.clear();
    static const workbench::HotkeyCustomConfig kEmptyCustom;
    const std::string profile = m_host ? m_host->GetUiPreferences().hotkey_profile : "ad";
    const auto&       custom  = m_host ? m_host->GetCustomHotkeys() : kEmptyCustom;

    for (const auto& def : workbench::BuiltinWorkbenchHotkeys())
    {
        HotkeyItemEntry item;
        item.is_workbench     = true;
        item.id               = def.id;
        item.scope            = def.scope;
        item.is_core_featured = def.is_core_featured;
        item.title            = def.title;
        item.description      = def.description;
        item.keywords         = def.keywords;
        item.default_key      = workbench::GetDefaultWorkbenchHotkey(def.id, profile);
        item.current_key      = workbench::ResolveWorkbenchHotkey(def.id, profile, custom);
        item.icon             = IconForEntry(item.scope, item.id);
        m_allItems.push_back(std::move(item));
    }

    if (m_host)
    {
        std::vector<TOOL_ACTION*> actions;
        // Pass aLoadKifaces=false so opening Hotkeys Center NEVER blocks the UI thread cold-loading
        // a 40 MB unloaded _pcbnew/_eeschema DLL; curated core actions from both domains are
        // supplemented below if an editor DLL isn't loaded yet!
        m_host->CollectAllEditableKicadActions(actions, false);
        std::unordered_set<std::string> seen;

        for (TOOL_ACTION* action : actions)
        {
            if (!action)
            {
                continue;
            }
            const std::string& name = action->GetName();
            if (name.empty() || !seen.insert(name).second)
            {
                continue;
            }
            const wxString friendly = action->GetFriendlyName();
            if (friendly.IsEmpty())
            {
                continue;
            }

            const auto* meta = workbench::FindCuratedCoreKicadAction(name);
            HotkeyItemEntry item;
            item.is_workbench     = false;
            item.id               = name;
            item.scope            = meta ? meta->scope : ScopeFromKicadActionName(name);
            item.is_core_featured = (meta != nullptr);
            item.title            = meta ? meta->title : SafeUtf8(friendly);
            item.description      = meta ? meta->description : SafeUtf8(action->GetDescription());
            if (item.description.empty())
            {
                item.description = name;
            }
            item.keywords = meta
                                ? (meta->keywords + " " + name + " " + SafeUtf8(friendly))
                                : (name + " " + SafeUtf8(friendly));

            const int defCode = action->GetDefaultHotKey();
            item.default_key  = (defCode > 0)
                                    ? workbench::NormalizeShortcutString(SafeUtf8(KeyNameFromKeyCode(defCode)))
                                    : std::string();

            const auto itOver = custom.kicad_action_overrides.find(name);
            if (itOver != custom.kicad_action_overrides.end())
            {
                item.current_key = workbench::NormalizeShortcutString(itOver->second);
            }
            else
            {
                const int curCode = action->GetHotKey();
                item.current_key  = (curCode > 0)
                                        ? workbench::NormalizeShortcutString(SafeUtf8(KeyNameFromKeyCode(curCode)))
                                        : std::string();
            }
            item.icon = IconForEntry(item.scope, name);
            m_allItems.push_back(std::move(item));
        }

        // Preserve logical ordering: Core curated KiCad actions first, then alphabetical
        const size_t wbCount = workbench::BuiltinWorkbenchHotkeys().size();
        std::stable_sort(m_allItems.begin() + static_cast<std::ptrdiff_t>(wbCount), m_allItems.end(),
                         [](const HotkeyItemEntry& a, const HotkeyItemEntry& b)
                         {
                             if (a.is_core_featured != b.is_core_featured)
                             {
                                 return a.is_core_featured > b.is_core_featured;
                             }
                             if (a.scope != b.scope)
                             {
                                 return static_cast<int>(a.scope) < static_cast<int>(b.scope);
                             }
                             return a.title < b.title;
                         });
    }

    updateHeaderStats();
}

void LIXTEEN_HOTKEYS_DIALOG::rebuildSuggestionChips()
{
    if (!m_suggestPanel || !m_suggestSizer)
        return;

    m_suggestPanel->DestroyChildren();
    m_suggestSizer->Clear(false);

    const std::vector<std::string> tokens = SplitLowerTokens(m_searchQuery);
    if (tokens.empty())
    {
        m_suggestPanel->Hide();
        Layout();
        return;
    }

    std::vector<std::pair<std::string, std::string>> chips;  // (display, query)
    std::unordered_set<std::string>                  seen;

    for (const auto& grp : EdaHotkeySynonymGroups())
    {
        bool matched = false;
        for (const auto& tok : tokens)
        {
            for (const char* term : grp.terms)
            {
                const std::string tl = LowerAscii(term);
                if (tl == tok || (tok.size() >= 1 && tl.find(tok) != std::string::npos) ||
                    (tl.size() >= 2 && tok.find(tl) != std::string::npos))
                {
                    matched = true;
                    break;
                }
            }
            if (matched) break;
        }
        if (matched && seen.insert(grp.suggest_label).second)
        {
            chips.emplace_back(grp.suggest_label, grp.terms.front());
            if (chips.size() >= 5)
                break;
        }
    }

    if (chips.empty())
    {
        m_suggestPanel->Hide();
        Layout();
        return;
    }

    const MacThemePalette pal = GetMacPalette(m_dark);
    m_suggestPanel->SetBackgroundColour(pal.chromeBg);

    auto* lbl = new wxStaticText(m_suggestPanel, wxID_ANY, wxString::FromUTF8("联想推荐:"));
    lbl->SetForegroundColour(pal.textSecondary);
    lbl->SetBackgroundColour(pal.chromeBg);
    lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -1.2));
    m_suggestSizer->Add(lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    for (const auto& [disp, q] : chips)
    {
        auto* btn = new MacToolbarButton(
            m_suggestPanel, wxID_ANY, wxString::FromUTF8(disp),
            MacIconId::None, MacButtonVariant::Capsule);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(22);
        btn->ApplyTheme(m_dark);
        btn->Bind(wxEVT_BUTTON, [this, q](wxCommandEvent&) {
            SetSearchQuery(q);
        });
        m_suggestSizer->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
    }

    m_suggestPanel->Show();
    m_suggestPanel->Layout();
    Layout();
}

void LIXTEEN_HOTKEYS_DIALOG::rebuildFilteredList()
{
    m_filteredIndices.clear();
    const std::vector<std::string> tokens = SplitLowerTokens(m_searchQuery);
    const std::string keyFilterNorm       = workbench::NormalizeShortcutString(m_keyLookupFilter);
    const bool hasActiveFilter            = !tokens.empty() || !keyFilterNorm.empty();

    std::vector<std::pair<int, size_t>> scoredMatches;
    scoredMatches.reserve(m_allItems.size());

    for (size_t i = 0; i < m_allItems.size(); ++i)
    {
        const auto& item = m_allItems[i];
        bool tabMatch    = true;
        switch (m_activeTab)
        {
        case CategoryTab::Core:
            tabMatch = hasActiveFilter ? true : item.is_core_featured;
            break;
        case CategoryTab::Global:
            tabMatch = (item.scope == workbench::HotkeyScope::Global);
            break;
        case CategoryTab::Schematic:
            tabMatch = (item.scope == workbench::HotkeyScope::Schematic ||
                        item.scope == workbench::HotkeyScope::Symbol);
            break;
        case CategoryTab::Pcb:
            tabMatch = (item.scope == workbench::HotkeyScope::Pcb ||
                        item.scope == workbench::HotkeyScope::Footprint);
            break;
        case CategoryTab::Modified:
            tabMatch = (item.current_key != item.default_key);
            break;
        case CategoryTab::All:
            tabMatch = true;
            break;
        }
        if (!tabMatch)
        {
            continue;
        }

        if (!keyFilterNorm.empty() && item.current_key != keyFilterNorm)
        {
            continue;
        }

        int totalScore = item.is_core_featured ? 10 : 0;
        if (!tokens.empty())
        {
            const std::string titleLower = LowerAscii(item.title);
            const std::string keyLower   = LowerAscii(item.current_key);
            const std::string haystack   = LowerAscii(
                item.title + " " + item.description + " " + item.keywords + " " +
                item.id + " " + item.current_key);
            const auto titleCps = DecodeUtf8Codepoints(titleLower);
            const auto hayCps   = DecodeUtf8Codepoints(haystack);

            bool allMatch = true;
            for (const auto& tok : tokens)
            {
                const int sc = ScoreTokenAgainstEntry(tok, titleLower, keyLower, haystack, titleCps, hayCps);
                if (sc <= 0)
                {
                    allMatch = false;
                    break;
                }
                totalScore += sc;
            }
            if (!allMatch)
            {
                continue;
            }
        }

        scoredMatches.emplace_back(totalScore, i);
    }

    if (!tokens.empty())
    {
        std::stable_sort(scoredMatches.begin(), scoredMatches.end(),
                         [](const auto& a, const auto& b) { return a.first > b.first; });
    }

    m_filteredIndices.reserve(scoredMatches.size());
    for (const auto& [sc, idx] : scoredMatches)
    {
        (void)sc;
        m_filteredIndices.push_back(idx);
    }

    rebuildSuggestionChips();

    if (m_listBox)
    {
        m_listBox->RefreshCount();
        if (!m_filteredIndices.empty())
        {
            m_listBox->SetSelection(0);
        }
    }

    if (m_statusLabel)
    {
        setStatusMessage(wxString::FromUTF8(
            "共匹配 " + std::to_string(m_filteredIndices.size()) + " 项命令 · 点击右侧键帽即可录制新快捷键"));
    }
}

void LIXTEEN_HOTKEYS_DIALOG::updateHeaderStats()
{
    int modifiedCount = 0;
    for (const auto& item : m_allItems)
    {
        if (item.current_key != item.default_key)
        {
            ++modifiedCount;
        }
    }

    if (m_modifiedBadge)
    {
        if (modifiedCount > 0)
        {
            m_modifiedBadge->SetBadge(
                wxString::FromUTF8("已自定义 " + std::to_string(modifiedCount) + " 项"),
                MacBadgeTone::Accent, true);
        }
        else
        {
            m_modifiedBadge->SetBadge(
                wxString::FromUTF8("默认快捷键"),
                MacBadgeTone::Neutral, true);
        }
    }
}

void LIXTEEN_HOTKEYS_DIALOG::applyTheme(bool aDark)
{
    m_dark = aDark;
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, aDark);

    if (m_titleLbl)
    {
        m_titleLbl->SetForegroundColour(pal.textPrimary);
        m_titleLbl->SetBackgroundColour(pal.chromeBg);
    }
    if (m_hintLbl)
    {
        m_hintLbl->SetForegroundColour(pal.textSecondary);
        m_hintLbl->SetBackgroundColour(pal.chromeBg);
    }
    if (m_modifiedBadge)
    {
        m_modifiedBadge->SetBackgroundColour(pal.chromeBg);
        m_modifiedBadge->ApplyTheme(aDark);
    }
    if (m_searchCard)
    {
        m_searchCard->SetCardColours(pal.surfaceBg, pal.btnCapsuleBorder);
    }
    if (auto* scIcon = dynamic_cast<MacSearchIcon*>(m_searchIconCtrl))
    {
        scIcon->ApplyTheme(aDark);
    }
    if (m_searchCtrl)
    {
        m_searchCtrl->SetBackgroundColour(pal.surfaceBg);
        m_searchCtrl->SetForegroundColour(pal.textPrimary);
    }
    if (m_searchClearBtn)
    {
        m_searchClearBtn->SetBackgroundColour(pal.surfaceBg);
        m_searchClearBtn->ApplyTheme(aDark);
    }
    if (m_keyLookupBtn)
    {
        m_keyLookupBtn->SetBackgroundColour(pal.chromeBg);
        m_keyLookupBtn->ApplyTheme(aDark);
    }
    if (m_catSeg)
    {
        m_catSeg->SetBackgroundColour(pal.chromeBg);
        m_catSeg->ApplyTheme(aDark);
    }
    if (m_conflictCard)
    {
        const wxColour warnBg  = aDark ? wxColour(58, 42, 16) : wxColour(255, 247, 232);
        const wxColour warnBdr = pal.statusAmber;
        m_conflictCard->SetCardColours(warnBg, warnBdr);
        if (m_conflictLabel)
        {
            m_conflictLabel->SetBackgroundColour(warnBg);
            m_conflictLabel->SetForegroundColour(pal.textPrimary);
        }
        if (m_conflictReplaceBtn)
            m_conflictReplaceBtn->ApplyTheme(aDark);
        if (m_conflictSwapBtn)
            m_conflictSwapBtn->ApplyTheme(aDark);
        if (m_conflictCancelBtn)
            m_conflictCancelBtn->ApplyTheme(aDark);
    }
    if (m_listCard)
    {
        m_listCard->SetCardColours(pal.surfaceBg, pal.hairline);
    }
    if (m_listBox)
    {
        m_listBox->ApplyTheme(aDark);
    }
    if (m_statusLabel)
    {
        m_statusLabel->SetBackgroundColour(pal.chromeBg);
        m_statusLabel->SetForegroundColour(pal.textSecondary);
    }
    for (MacToolbarButton* btn : {m_importBtn, m_exportBtn, m_resetAllBtn, m_doneBtn})
    {
        if (btn)
        {
            btn->SetBackgroundColour(pal.chromeBg);
            btn->ApplyTheme(aDark);
        }
    }

    Refresh();
}

void LIXTEEN_HOTKEYS_DIALOG::setStatusMessage(const wxString& aMsg, bool aWarning)
{
    if (!m_statusLabel)
    {
        return;
    }
    const MacThemePalette pal = GetMacPalette(m_dark);
    m_statusLabel->SetForegroundColour(aWarning ? pal.statusAmber : pal.textSecondary);
    m_statusLabel->SetLabel(aMsg);
    Layout();
}

void LIXTEEN_HOTKEYS_DIALOG::startRecordingByAllIndex(int aAllIdx)
{
    if (aAllIdx < 0 || static_cast<size_t>(aAllIdx) >= m_allItems.size())
    {
        return;
    }

    m_resetArmed = false;
    if (m_resetAllBtn)
    {
        m_resetAllBtn->SetLabel(wxString::FromUTF8("恢复全部默认"));
    }
    CancelConflict();
    if (m_keyLookupArmed)
    {
        m_keyLookupArmed = false;
        if (m_keyLookupBtn)
        {
            m_keyLookupBtn->SetActive(false);
            m_keyLookupBtn->SetLabel(wxString::FromUTF8(
                m_keyLookupFilter.empty() ? "按键查功能"
                                          : ("筛选: " + m_keyLookupFilter + "  ✕")));
        }
    }

    m_recordingAllIndex = aAllIdx;
    m_recordingModPreview.clear();
    if (m_listBox)
    {
        m_listBox->SetFocus();
        m_listBox->Refresh();
    }
    setStatusMessage(wxString::FromUTF8(
        "录制「" + m_allItems[static_cast<size_t>(aAllIdx)].title +
        "」：直接按键 · Backspace 清除 · Esc 取消"));
}

void LIXTEEN_HOTKEYS_DIALOG::stopRecording()
{
    if (m_recordingAllIndex >= 0 || !m_recordingModPreview.empty())
    {
        m_recordingAllIndex = -1;
        m_recordingModPreview.clear();
        if (m_listBox)
        {
            m_listBox->Refresh();
        }
    }
}

void LIXTEEN_HOTKEYS_DIALOG::clearRowByVisibleIndex(int aVisibleRow)
{
    if (aVisibleRow < 0 || static_cast<size_t>(aVisibleRow) >= m_filteredIndices.size())
    {
        return;
    }
    const int allIdx = static_cast<int>(m_filteredIndices[static_cast<size_t>(aVisibleRow)]);
    stopRecording();
    CancelConflict();
    if (applyNewKeyDirect(allIdx, ""))
    {
        setStatusMessage(wxString::FromUTF8(
            "✓ 已清除「" + m_allItems[static_cast<size_t>(allIdx)].title + "」的快捷键"));
    }
}

void LIXTEEN_HOTKEYS_DIALOG::resetRowByVisibleIndex(int aVisibleRow)
{
    if (aVisibleRow < 0 || static_cast<size_t>(aVisibleRow) >= m_filteredIndices.size())
    {
        return;
    }
    const int allIdx = static_cast<int>(m_filteredIndices[static_cast<size_t>(aVisibleRow)]);
    stopRecording();
    CancelConflict();
    m_recordingAllIndex = allIdx;
    const std::string defKey = m_allItems[static_cast<size_t>(allIdx)].default_key;
    if (defKey.empty())
    {
        m_recordingAllIndex = -1;
        applyNewKeyDirect(allIdx, "");
        return;
    }
    (void)handleCapturedKeyForRecording(defKey);
}

bool LIXTEEN_HOTKEYS_DIALOG::applyNewKeyDirect(int aAllIdx, const std::string& aCanonicalKey)
{
    if (aAllIdx < 0 || static_cast<size_t>(aAllIdx) >= m_allItems.size())
    {
        return false;
    }
    auto& item = m_allItems[static_cast<size_t>(aAllIdx)];
    const std::string norm = aCanonicalKey.empty()
                                 ? std::string()
                                 : workbench::NormalizeShortcutString(aCanonicalKey);

    bool ok = true;
    if (m_host)
    {
        if (item.is_workbench)
        {
            ok = m_host->SetWorkbenchCustomHotkey(item.id, norm, true);
        }
        else
        {
            ok = m_host->SetKicadActionCustomHotkey(item.id, norm, true);
        }
    }
    if (!ok)
    {
        return false;
    }

    item.current_key = norm;
    updateHeaderStats();
    if (m_activeTab == CategoryTab::Modified)
    {
        rebuildFilteredList();
    }
    else if (m_listBox)
    {
        m_listBox->Refresh();
    }
    return true;
}

void LIXTEEN_HOTKEYS_DIALOG::showConflictBanner(int aTargetAllIdx,
                                                int aOtherAllIdx,
                                                const std::string& aPendingKey)
{
    m_conflictPending    = true;
    m_conflictTargetAll  = aTargetAllIdx;
    m_conflictOtherAll   = aOtherAllIdx;
    m_conflictPendingKey = aPendingKey;

    if (m_conflictLabel && aOtherAllIdx >= 0 &&
        static_cast<size_t>(aOtherAllIdx) < m_allItems.size())
    {
        const auto& other = m_allItems[static_cast<size_t>(aOtherAllIdx)];
        const auto& targ  = m_allItems[static_cast<size_t>(aTargetAllIdx)];
        m_conflictLabel->SetLabel(wxString::FromUTF8(
            "冲突：[" + FormatKeycapDisplay(aPendingKey) + "] 已分配给「" +
            other.title + "（" + ScopeLabelUtf8(other.scope) + "）」"));

        if (m_conflictSwapBtn)
        {
            m_conflictSwapBtn->Show(!targ.current_key.empty());
        }
    }
    if (m_conflictCard)
    {
        m_conflictCard->Show();
    }
    Layout();
    Refresh();
    setStatusMessage(wxString::FromUTF8("发现同作用域按键冲突，请选择「替换并解绑旧项」或「互换按键」"), true);
}

void LIXTEEN_HOTKEYS_DIALOG::CancelConflict()
{
    if (!m_conflictPending)
    {
        return;
    }
    m_conflictPending   = false;
    m_conflictTargetAll = -1;
    m_conflictOtherAll  = -1;
    m_conflictPendingKey.clear();
    if (m_conflictCard)
    {
        m_conflictCard->Hide();
        Layout();
        Refresh();
    }
}

bool LIXTEEN_HOTKEYS_DIALOG::AcceptConflictReplace()
{
    if (!m_conflictPending || m_conflictTargetAll < 0 || m_conflictOtherAll < 0)
    {
        return false;
    }
    const int         targetIdx = m_conflictTargetAll;
    const int         otherIdx  = m_conflictOtherAll;
    const std::string newKey    = m_conflictPendingKey;
    CancelConflict();

    // Unbind previous holder (and any other colliding slot just in case)
    if (otherIdx >= 0 && static_cast<size_t>(otherIdx) < m_allItems.size())
    {
        auto& other = m_allItems[static_cast<size_t>(otherIdx)];
        if (m_host)
        {
            if (other.is_workbench)
                (void)m_host->SetWorkbenchCustomHotkey(other.id, "", false);
            else
                (void)m_host->SetKicadActionCustomHotkey(other.id, "", false);
        }
        other.current_key.clear();
    }

    if (!applyNewKeyDirect(targetIdx, newKey))
    {
        return false;
    }
    setStatusMessage(wxString::FromUTF8(
        "✓ 已生效：「" + m_allItems[static_cast<size_t>(targetIdx)].title + "」 → [" +
        FormatKeycapDisplay(newKey) + "]"));
    return true;
}

bool LIXTEEN_HOTKEYS_DIALOG::AcceptConflictSwap()
{
    if (!m_conflictPending || m_conflictTargetAll < 0 || m_conflictOtherAll < 0)
    {
        return false;
    }
    const int         targetIdx  = m_conflictTargetAll;
    const int         otherIdx   = m_conflictOtherAll;
    const std::string newKey     = m_conflictPendingKey;
    const std::string prevTarget = m_allItems[static_cast<size_t>(targetIdx)].current_key;
    CancelConflict();

    auto& other = m_allItems[static_cast<size_t>(otherIdx)];
    if (m_host)
    {
        if (other.is_workbench)
            (void)m_host->SetWorkbenchCustomHotkey(other.id, prevTarget, false);
        else
            (void)m_host->SetKicadActionCustomHotkey(other.id, prevTarget, false);
    }
    other.current_key = prevTarget;

    if (!applyNewKeyDirect(targetIdx, newKey))
    {
        return false;
    }
    setStatusMessage(wxString::FromUTF8(
        "✓ 已互换：「" + m_allItems[static_cast<size_t>(targetIdx)].title + "」↔「" +
        other.title + "」"));
    return true;
}

bool LIXTEEN_HOTKEYS_DIALOG::handleCapturedKeyForRecording(const std::string& aCanonicalKey)
{
    if (m_recordingAllIndex < 0 || static_cast<size_t>(m_recordingAllIndex) >= m_allItems.size())
    {
        return false;
    }

    const int targetIdx = m_recordingAllIndex;
    auto&     target    = m_allItems[static_cast<size_t>(targetIdx)];
    const std::string norm = aCanonicalKey.empty()
                                 ? std::string()
                                 : workbench::NormalizeShortcutString(aCanonicalKey);

    if (norm.empty())
    {
        stopRecording();
        if (applyNewKeyDirect(targetIdx, ""))
        {
            setStatusMessage(wxString::FromUTF8("✓ 已清除「" + target.title + "」的快捷键"));
            return true;
        }
        return false;
    }

    if (workbench::IsReservedSystemShortcut(norm))
    {
        stopRecording();
        setStatusMessage(wxString::FromUTF8("[" + norm + "] 为系统保留快捷键，不能覆盖分配"), true);
        return false;
    }

    if (!target.is_workbench && KeyCodeFromKeyName(wxString::FromUTF8(norm)) <= 0)
    {
        stopRecording();
        setStatusMessage(wxString::FromUTF8("[" + norm + "] 暂不支持绑定到此底层动作"), true);
        return false;
    }

    if (norm == target.current_key)
    {
        stopRecording();
        setStatusMessage(wxString::FromUTF8("「" + target.title + "」快捷键未变化"));
        return true;
    }

    // Check conflicting binding in overlapping scope
    for (size_t i = 0; i < m_allItems.size(); ++i)
    {
        if (static_cast<int>(i) == targetIdx)
        {
            continue;
        }
        const auto& other = m_allItems[i];
        if (other.current_key == norm && workbench::ScopesCanConflict(target.scope, other.scope))
        {
            stopRecording();
            showConflictBanner(targetIdx, static_cast<int>(i), norm);
            return false;
        }
    }

    stopRecording();
    if (!applyNewKeyDirect(targetIdx, norm))
    {
        return false;
    }
    setStatusMessage(wxString::FromUTF8(
        "✓ 已生效：「" + target.title + "」 → [" + FormatKeycapDisplay(norm) + "]"));
    return true;
}

void LIXTEEN_HOTKEYS_DIALOG::onCharHook(wxKeyEvent& aEvent)
{
    const int code = aEvent.GetKeyCode();

    // Modifier-only press during recording: live preview
    const bool isModOnly = (code == WXK_CONTROL || code == WXK_SHIFT || code == WXK_ALT ||
                            code == WXK_RAW_CONTROL || code == WXK_NONE);
    if (isModOnly)
    {
        if (m_recordingAllIndex >= 0)
        {
            std::string preview;
            if (aEvent.ControlDown())
                preview += "Ctrl + ";
            if (aEvent.AltDown())
                preview += "Alt + ";
            if (aEvent.ShiftDown())
                preview += "Shift + ";
            m_recordingModPreview = preview;
            if (m_listBox)
            {
                m_listBox->Refresh();
            }
        }
        aEvent.Skip();
        return;
    }

    if (m_recordingAllIndex >= 0)
    {
        if (code == WXK_ESCAPE)
        {
            stopRecording();
            setStatusMessage(wxString::FromUTF8("已取消本次快捷键录制"));
            return;
        }
        if (code == WXK_BACK && !aEvent.ControlDown() && !aEvent.AltDown() && !aEvent.ShiftDown())
        {
            handleCapturedKeyForRecording("");
            return;
        }
        const std::string key = LIXTEEN_WORKBENCH_HOST::KeyEventToCanonicalShortcut(aEvent);
        if (!key.empty())
        {
            handleCapturedKeyForRecording(key);
        }
        return;
    }

    if (m_keyLookupArmed)
    {
        if (code == WXK_ESCAPE)
        {
            m_keyLookupArmed = false;
            if (m_keyLookupBtn)
            {
                m_keyLookupBtn->SetActive(false);
                m_keyLookupBtn->SetLabel(wxString::FromUTF8("按键查功能"));
            }
            setStatusMessage(wxString::FromUTF8("已退出按键筛选模式"));
            return;
        }
        const std::string key = LIXTEEN_WORKBENCH_HOST::KeyEventToCanonicalShortcut(aEvent);
        if (!key.empty())
        {
            m_keyLookupArmed  = false;
            m_keyLookupFilter = key;
            if (m_keyLookupBtn)
            {
                m_keyLookupBtn->SetActive(true);
                m_keyLookupBtn->SetLabel(wxString::FromUTF8("筛选: " + key + "  ✕"));
                Layout();
            }
            rebuildFilteredList();
            setStatusMessage(wxString::FromUTF8(
                "已筛选绑定了 [" + FormatKeycapDisplay(key) + "] 的 " +
                std::to_string(m_filteredIndices.size()) + " 项命令"));
        }
        return;
    }

    if (m_conflictPending)
    {
        if (code == WXK_ESCAPE)
        {
            CancelConflict();
            return;
        }
        if (code == WXK_RETURN || code == WXK_NUMPAD_ENTER)
        {
            AcceptConflictReplace();
            return;
        }
    }

    if (code == WXK_ESCAPE)
    {
        EndModal(wxID_OK);
        return;
    }

    if ((code == WXK_RETURN || code == WXK_NUMPAD_ENTER) && m_listBox && m_listBox->HasFocus())
    {
        const int sel = m_listBox->GetSelection();
        if (sel >= 0 && static_cast<size_t>(sel) < m_filteredIndices.size())
        {
            StartRecordingVisibleRow(sel);
            return;
        }
    }

    aEvent.Skip();
}

void LIXTEEN_HOTKEYS_DIALOG::onKeyUp(wxKeyEvent& aEvent)
{
    if (m_recordingAllIndex >= 0 && !m_recordingModPreview.empty())
    {
        std::string preview;
        if (aEvent.ControlDown())
            preview += "Ctrl + ";
        if (aEvent.AltDown())
            preview += "Alt + ";
        if (aEvent.ShiftDown())
            preview += "Shift + ";
        if (preview != m_recordingModPreview)
        {
            m_recordingModPreview = preview;
            if (m_listBox)
            {
                m_listBox->Refresh();
            }
        }
    }
    aEvent.Skip();
}

void LIXTEEN_HOTKEYS_DIALOG::onSearchText(wxCommandEvent&)
{
    stopRecording();
    m_searchQuery = m_searchCtrl ? TrimAscii(SafeUtf8(m_searchCtrl->GetValue())) : std::string();
    if (m_searchClearBtn)
    {
        m_searchClearBtn->Show(!m_searchQuery.empty());
        if (m_searchCard)
        {
            m_searchCard->Layout();
        }
    }
    if (m_searchQuery.empty())
    {
        m_searchDebounceTimer.Stop();
        rebuildFilteredList();
    }
    else
    {
        m_searchDebounceTimer.StartOnce(110);
    }
}

void LIXTEEN_HOTKEYS_DIALOG::onSearchClear(wxCommandEvent&)
{
    if (m_searchCtrl)
    {
        m_searchCtrl->SetValue(wxEmptyString);
        m_searchCtrl->SetFocus();
    }
}

void LIXTEEN_HOTKEYS_DIALOG::onKeyLookupToggle(wxCommandEvent&)
{
    stopRecording();
    if (!m_keyLookupFilter.empty())
    {
        m_keyLookupFilter.clear();
        m_keyLookupArmed = false;
        if (m_keyLookupBtn)
        {
            m_keyLookupBtn->SetActive(false);
            m_keyLookupBtn->SetLabel(wxString::FromUTF8("按键查功能"));
            Layout();
        }
        rebuildFilteredList();
        setStatusMessage(wxString::FromUTF8("已清除按键筛选"));
        return;
    }

    m_keyLookupArmed = !m_keyLookupArmed;
    if (m_keyLookupBtn)
    {
        m_keyLookupBtn->SetActive(m_keyLookupArmed);
        m_keyLookupBtn->SetLabel(wxString::FromUTF8(
            m_keyLookupArmed ? "请按键查功能..." : "按键查功能"));
        Layout();
    }
    if (m_keyLookupArmed)
    {
        if (m_listBox)
        {
            m_listBox->SetFocus();
        }
        setStatusMessage(wxString::FromUTF8("请直接按下要查询的键盘按键或组合键..."));
    }
}

void LIXTEEN_HOTKEYS_DIALOG::onImportClicked(wxCommandEvent&)
{
    if (!m_host)
    {
        return;
    }
    wxFileDialog dlg(this, wxString::FromUTF8("导入自定义快捷键方案 (JSON)"),
                     wxEmptyString, wxS("lixteen_hotkeys.json"),
                     wxString::FromUTF8("JSON 快捷键方案 (*.json)|*.json|所有文件 (*.*)|*.*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK)
    {
        return;
    }
    if (m_host->ImportCustomHotkeysFromFile(std::filesystem::path(dlg.GetPath().wc_str())))
    {
        stopRecording();
        CancelConflict();
        reloadAllItems();
        rebuildFilteredList();
        setStatusMessage(wxString::FromUTF8("✓ 已导入并即时生效自定义快捷键方案"));
    }
    else
    {
        setStatusMessage(wxString::FromUTF8("导入失败：无效的 JSON 快捷键文件"), true);
    }
}

void LIXTEEN_HOTKEYS_DIALOG::onExportClicked(wxCommandEvent&)
{
    if (!m_host)
    {
        return;
    }
    wxFileDialog dlg(this, wxString::FromUTF8("导出自定义快捷键方案 (JSON)"),
                     wxEmptyString, wxS("lixteen_hotkeys.json"),
                     wxString::FromUTF8("JSON 快捷键方案 (*.json)|*.json"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK)
    {
        return;
    }
    if (m_host->ExportCustomHotkeysToFile(std::filesystem::path(dlg.GetPath().wc_str())))
    {
        setStatusMessage(wxString::FromUTF8("✓ 已导出快捷键配置到指定文件"));
    }
    else
    {
        setStatusMessage(wxString::FromUTF8("导出快捷键配置失败"), true);
    }
}

void LIXTEEN_HOTKEYS_DIALOG::onResetAllClicked(wxCommandEvent&)
{
    if (!m_resetArmed)
    {
        m_resetArmed = true;
        if (m_resetAllBtn)
        {
            m_resetAllBtn->SetLabel(wxString::FromUTF8("再次点击确认恢复"));
            Layout();
        }
        setStatusMessage(wxString::FromUTF8("请再次点击「再次点击确认恢复」以重置全部自定义快捷键"), true);
        return;
    }
    ResetAllDefaultsImmediate();
}

// Programmatic verification & helper APIs
void LIXTEEN_HOTKEYS_DIALOG::SelectCategoryTab(int aIndex)
{
    const int clamped = std::clamp(aIndex, 0, 5);
    if (m_catSeg)
    {
        m_catSeg->SetSelectedIndex(clamped);
    }
    m_activeTab = static_cast<CategoryTab>(clamped);
    rebuildFilteredList();
}

void LIXTEEN_HOTKEYS_DIALOG::SetSearchQuery(const std::string& aQuery)
{
    m_searchDebounceTimer.Stop();
    if (m_searchCtrl)
    {
        m_searchCtrl->ChangeValue(wxString::FromUTF8(aQuery));
    }
    m_searchQuery = TrimAscii(aQuery);
    if (m_searchClearBtn)
    {
        m_searchClearBtn->Show(!m_searchQuery.empty());
    }
    rebuildFilteredList();
}

bool LIXTEEN_HOTKEYS_DIALOG::StartRecordingVisibleRow(int aVisibleRow)
{
    if (aVisibleRow < 0 || static_cast<size_t>(aVisibleRow) >= m_filteredIndices.size())
    {
        return false;
    }
    const int allIdx = static_cast<int>(m_filteredIndices[static_cast<size_t>(aVisibleRow)]);
    startRecordingByAllIndex(allIdx);
    return IsRecording();
}

bool LIXTEEN_HOTKEYS_DIALOG::SimulateKeyCapture(const std::string& aCanonicalKey)
{
    return handleCapturedKeyForRecording(aCanonicalKey);
}

void LIXTEEN_HOTKEYS_DIALOG::ResetAllDefaultsImmediate()
{
    m_resetArmed = false;
    if (m_resetAllBtn)
    {
        m_resetAllBtn->SetLabel(wxString::FromUTF8("恢复全部默认"));
        Layout();
    }
    stopRecording();
    CancelConflict();
    if (m_host)
    {
        m_host->ResetAllCustomHotkeys(true);
    }
    reloadAllItems();
    rebuildFilteredList();
    setStatusMessage(wxString::FromUTF8("✓ 已恢复全部默认快捷键并生效"));
}

std::string LIXTEEN_HOTKEYS_DIALOG::GetVisibleItemKey(int aVisibleRow) const
{
    if (aVisibleRow < 0 || static_cast<size_t>(aVisibleRow) >= m_filteredIndices.size())
    {
        return {};
    }
    const size_t allIdx = m_filteredIndices[static_cast<size_t>(aVisibleRow)];
    if (allIdx >= m_allItems.size())
    {
        return {};
    }
    return m_allItems[allIdx].current_key;
}

}  // namespace lixteen::wb
