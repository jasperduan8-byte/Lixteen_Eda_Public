#include "kicad_wb/lixteen_parts_preview_widgets.h"
#include "kicad_wb/parts_db/parts_preview_internal.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/time.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lixteen::wb
{
using namespace lixteen::wb::preview_detail;
using lixteen::util::TrimAscii;

// ============================================================================
// PartSymbolPreviewCanvas — Authentic, Compact AD/IEEE Schematic Symbols
// ============================================================================
PartSymbolPreviewCanvas::PartSymbolPreviewCanvas(wxWindow* aParent, int aHeightDip, bool aDark, bool aCompact)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxSize(-1, aHeightDip), wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    , m_dark(aDark)
    , m_compact(aCompact)
    , m_resizeSettleTimer(this)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(wxSize(FromDIP(aCompact ? 140 : 220), FromDIP(aHeightDip)));
    Bind(wxEVT_PAINT, &PartSymbolPreviewCanvas::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        m_frameCacheDirty = true;
        Refresh(false);
    }, m_resizeSettleTimer.GetId());
    Bind(wxEVT_LEFT_DOWN, &PartSymbolPreviewCanvas::onLeftDown, this);
    Bind(wxEVT_LEFT_UP, &PartSymbolPreviewCanvas::onLeftUp, this);
    Bind(wxEVT_MOTION, &PartSymbolPreviewCanvas::onMotion, this);
    Bind(wxEVT_MOUSEWHEEL, &PartSymbolPreviewCanvas::onMouseWheel, this);
    Bind(wxEVT_LEFT_DCLICK, &PartSymbolPreviewCanvas::onLeftDClick, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &PartSymbolPreviewCanvas::onCaptureLost, this);
}

void PartSymbolPreviewCanvas::invalidateFrameCache()
{
    m_frameCacheDirty = true;
    Refresh(false);
}

void PartSymbolPreviewCanvas::ResetView()
{
    m_zoom = 1.0;
    m_panX = 0.0;
    m_panY = 0.0;
    invalidateFrameCache();
}

void PartSymbolPreviewCanvas::SetHighlightedPinNumber(const std::string& aPinNum)
{
    if (m_highlightPinNum != aPinNum)
    {
        m_highlightPinNum = aPinNum;
        invalidateFrameCache();
    }
}

void PartSymbolPreviewCanvas::SetDnpOverlay(bool aDnp)
{
    if (m_dnpOverlay != aDnp)
    {
        m_dnpOverlay = aDnp;
        invalidateFrameCache();
    }
}

int PartSymbolPreviewCanvas::SetLiveSymbolGeom(const RealKiCadSymbolGeom& aGeom,
                                               const std::string&         aSymbolLabel,
                                               const std::string&         aDisplayVal,
                                               int                        aActiveUnit,
                                               bool                       aDnp)
{
    m_spec           = agent::SynthSymbolSpec{};
    m_realGeom       = aGeom;
    m_hasRealGeom    = aGeom.valid;
    m_hasSpec        = aGeom.valid;
    m_missingDiskSym = !aGeom.valid;
    m_symbolIdLabel  = aSymbolLabel;
    m_partValue      = aDisplayVal;
    m_partCategory.clear();
    m_partSpecs.clear();
    m_dnpOverlay     = aDnp;
    m_activeUnit     = std::max(1, aActiveUnit);
    m_maxUnits       = 1;
    for (const auto& p : m_realGeom.pins)
    {
        if (p.unit >= 1) m_maxUnits = std::max(m_maxUnits, p.unit);
    }
    if (m_activeUnit > m_maxUnits) m_activeUnit = 1;
    invalidateFrameCache();
    return m_maxUnits;
}

void PartSymbolPreviewCanvas::onLeftDown(wxMouseEvent& aEvt)
{
    const wxPoint pos = aEvt.GetPosition();
    if (m_btnResetRect.Contains(pos))
    {
        ResetView();
        return;
    }
    m_dragging    = true;
    m_lastDragPos = pos;
    if (!HasCapture()) CaptureMouse();
    aEvt.Skip();
}

void PartSymbolPreviewCanvas::onLeftUp(wxMouseEvent& aEvt)
{
    if (m_dragging)
    {
        m_dragging = false;
        if (HasCapture()) ReleaseMouse();
    }
    aEvt.Skip();
}

void PartSymbolPreviewCanvas::onCaptureLost(wxMouseCaptureLostEvent&)
{
    m_dragging = false;
}

void PartSymbolPreviewCanvas::onMotion(wxMouseEvent& aEvt)
{
    const wxPoint pos = aEvt.GetPosition();
    if (m_dragging)
    {
        m_panX += pos.x - m_lastDragPos.x;
        m_panY += pos.y - m_lastDragPos.y;
        m_lastDragPos = pos;
        invalidateFrameCache();
        return;
    }
    if (m_btnResetRect.Contains(pos)) SetCursor(wxCursor(wxCURSOR_HAND));
    else if (m_zoom > 1.01) SetCursor(wxCursor(wxCURSOR_SIZING));
    else SetCursor(wxNullCursor);
    aEvt.Skip();
}

void PartSymbolPreviewCanvas::onMouseWheel(wxMouseEvent& aEvt)
{
    if (aEvt.ControlDown() && aEvt.GetWheelRotation() != 0)
    {
        const double factor = (aEvt.GetWheelRotation() > 0) ? 1.18 : (1.0 / 1.18);
        m_zoom = std::clamp(m_zoom * factor, 0.60, 10.0);
        invalidateFrameCache();
        return;
    }
    aEvt.Skip();
}

void PartSymbolPreviewCanvas::onLeftDClick(wxMouseEvent& aEvt)
{
    if (!m_btnResetRect.Contains(aEvt.GetPosition())) ResetView();
}

void PartSymbolPreviewCanvas::paintZoomControls(wxGraphicsContext& gc, const wxSize& sz)
{
    wxFont f = GetFont();
    f.SetPointSize(7);
    f.SetWeight(wxFONTWEIGHT_BOLD);

    const int h   = FromDIP(16);
    const int rw  = FromDIP(28);
    const int pad = FromDIP(6);
    const int y0  = FromDIP(6);
    m_btnResetRect = wxRect(sz.x - pad - rw, y0, rw, h);

    gc.SetBrush(wxBrush(m_dark ? wxColour(30, 41, 59, 210) : wxColour(238, 242, 248)));
    gc.SetPen(wxPen(m_dark ? wxColour(71, 85, 105) : wxColour(203, 213, 225), 0.8));
    gc.DrawRoundedRectangle(m_btnResetRect.x, m_btnResetRect.y,
                            m_btnResetRect.width, m_btnResetRect.height, FromDIP(4));
    gc.SetFont(f, m_dark ? wxColour(190, 206, 228) : wxColour(51, 65, 85));
    double tw = 0, th = 0, td = 0, te = 0;
    const wxString rlbl = wxString::FromUTF8("重置");
    gc.GetTextExtent(rlbl, &tw, &th, &td, &te);
    gc.DrawText(rlbl, m_btnResetRect.x + (m_btnResetRect.width - tw) * 0.5,
                m_btnResetRect.y + (m_btnResetRect.height - th) * 0.5);

    if (std::abs(m_zoom - 1.0) > 0.02)
    {
        const wxString zLbl = wxString::Format("%d%%", static_cast<int>(std::lround(m_zoom * 100.0)));
        gc.GetTextExtent(zLbl, &tw, &th, &td, &te);
        gc.SetFont(f, m_dark ? wxColour(148, 163, 184) : wxColour(100, 116, 139));
        gc.DrawText(zLbl, m_btnResetRect.x - tw - FromDIP(5), y0 + (h - th) * 0.5);
    }
}

namespace
{

std::size_t FindBalancedSExprEnd(std::string_view sv, std::size_t openPos)
{
    if (openPos >= sv.size() || sv[openPos] != '(') return std::string_view::npos;
    int  depth = 0;
    bool inQ   = false;
    bool esc   = false;
    for (std::size_t i = openPos; i < sv.size(); ++i)
    {
        const char c = sv[i];
        if (inQ)
        {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') inQ = false;
            continue;
        }
        if (c == '"') inQ = true;
        else if (c == '(') ++depth;
        else if (c == ')')
        {
            --depth;
            if (depth == 0) return i + 1;
        }
    }
    return std::string_view::npos;
}

bool ExtractFirstQuotedString(std::string_view sv, std::size_t startPos, std::string& out, std::size_t* outAfterQuote = nullptr)
{
    const std::size_t q1 = sv.find('"', startPos);
    if (q1 == std::string_view::npos) return false;
    std::string res;
    bool        esc = false;
    for (std::size_t i = q1 + 1; i < sv.size(); ++i)
    {
        const char c = sv[i];
        if (esc)
        {
            res.push_back(c);
            esc = false;
            continue;
        }
        if (c == '\\')
        {
            esc = true;
            continue;
        }
        if (c == '"')
        {
            out = std::move(res);
            if (outAfterQuote) *outAfterQuote = i + 1;
            return true;
        }
        res.push_back(c);
    }
    return false;
}

bool ParseStrictSubSymbolUnitStyle(std::string_view subName, int& outUnit, int& outStyle)
{
    const std::size_t lastUs = subName.rfind('_');
    if (lastUs == std::string_view::npos || lastUs == 0 || lastUs + 1 >= subName.size()) return false;
    const std::string_view styleSv = subName.substr(lastUs + 1);
    for (char c : styleSv)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;

    const std::size_t prevUs = subName.rfind('_', lastUs - 1);
    if (prevUs == std::string_view::npos || prevUs + 1 >= lastUs) return false;
    const std::string_view unitSv = subName.substr(prevUs + 1, lastUs - prevUs - 1);
    for (char c : unitSv)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;

    const int u = std::atoi(std::string(unitSv).c_str());
    const int s = std::atoi(std::string(styleSv).c_str());
    if (u < 0 || u > 64 || s < 0 || s > 2) return false;
    outUnit  = u;
    outStyle = s;
    return true;
}

int ParseSExprFillType(std::string_view sv)
{
    const std::size_t fp = sv.find("(fill");
    if (fp == std::string_view::npos) return 0;
    const std::size_t fe = FindBalancedSExprEnd(sv, fp);
    if (fe == std::string_view::npos) return 0;
    const std::string_view fblk = sv.substr(fp, fe - fp);
    if (fblk.find("background") != std::string_view::npos) return 1;
    if (fblk.find("outline") != std::string_view::npos) return 2;
    return 0;
}

bool ParseTwoDoublesAfterTag(std::string_view sv, std::string_view tag, double& outA, double& outB)
{
    const std::size_t p = sv.find(tag);
    if (p == std::string_view::npos) return false;
    const std::size_t s = p + tag.size();
    std::istringstream iss{std::string(sv.substr(s, (std::min<std::size_t>)(64, sv.size() - s)))};
    return static_cast<bool>(iss >> outA >> outB);
}

bool ParseOneDoubleAfterTag(std::string_view sv, std::string_view tag, double& outA)
{
    const std::size_t p = sv.find(tag);
    if (p == std::string_view::npos) return false;
    const std::size_t s = p + tag.size();
    std::istringstream iss{std::string(sv.substr(s, (std::min<std::size_t>)(40, sv.size() - s)))};
    return static_cast<bool>(iss >> outA);
}

bool HasTopLevelHideFlag(std::string_view sv)
{
    // Checks for `(hide yes)` or bare `hide` at depth 1 inside `sv` (ignoring nested blocks like `(name ...)`).
    int  depth = 0;
    bool inQ   = false;
    bool esc   = false;
    for (std::size_t i = 0; i < sv.size(); ++i)
    {
        const char c = sv[i];
        if (inQ)
        {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') inQ = false;
            continue;
        }
        if (c == '"') { inQ = true; continue; }
        if (c == '(')
        {
            if (depth == 1 && sv.substr(i).rfind("(hide", 0) == 0)
            {
                const std::size_t he = FindBalancedSExprEnd(sv, i);
                if (he != std::string_view::npos)
                {
                    const std::string_view hb = sv.substr(i, he - i);
                    if (hb.find("no") == std::string_view::npos) return true;
                }
            }
            ++depth;
            continue;
        }
        if (c == ')') { --depth; continue; }
        if (depth == 1 && c == 'h' && sv.substr(i, 4) == "hide")
        {
            const bool leftOk  = (i == 0 || std::isspace(static_cast<unsigned char>(sv[i - 1])) || sv[i - 1] == '(');
            const bool rightOk = (i + 4 >= sv.size() || std::isspace(static_cast<unsigned char>(sv[i + 4])) || sv[i + 4] == ')');
            if (leftOk && rightOk) return true;
        }
    }
    return false;
}

bool FindTopLevelSymbolBlock(std::string_view content, std::string_view targetName, std::string_view& outBlk)
{
    // Walk top-level children of `(kicad_symbol_lib ...)` at depth == 1.
    const std::size_t rootOpen = content.find('(');
    if (rootOpen == std::string_view::npos) return false;
    int  depth = 0;
    bool inQ   = false;
    bool esc   = false;
    for (std::size_t i = rootOpen; i < content.size(); ++i)
    {
        const char c = content[i];
        if (inQ)
        {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') inQ = false;
            continue;
        }
        if (c == '"') { inQ = true; continue; }
        if (c == '(')
        {
            if (depth == 1 && content.substr(i).rfind("(symbol ", 0) == 0)
            {
                std::string symName;
                if (ExtractFirstQuotedString(content, i + 7, symName) && symName == targetName)
                {
                    const std::size_t endPos = FindBalancedSExprEnd(content, i);
                    if (endPos != std::string_view::npos)
                    {
                        outBlk = content.substr(i, endPos - i);
                        return true;
                    }
                }
            }
            ++depth;
        }
        else if (c == ')')
        {
            --depth;
        }
    }
    return false;
}

bool ParseKiCadSymBlockFromContent(std::string_view        content,
                                   const std::string&      aTargetSymName,
                                   agent::SynthSymbolSpec& aOutSpec,
                                   RealKiCadSymbolGeom&    aOutGeom,
                                   int                     aExtendsDepth = 0)
{
    if (aExtendsDepth > 3) return false;
    std::string_view blk;
    if (!FindTopLevelSymbolBlock(content, aTargetSymName, blk)) return false;

    aOutSpec                  = agent::SynthSymbolSpec{};
    aOutSpec.name             = aTargetSymName;
    aOutSpec.archetype        = "ic";
    aOutSpec.reference_prefix = "U";
    aOutSpec.default_value    = aTargetSymName;
    aOutGeom                  = RealKiCadSymbolGeom{};

    std::string extendsTarget;

    // Walk direct child S-expressions at depth == 1 inside top-level `(symbol "Target" ...)`
    int  depth = 0;
    bool inQ   = false;
    bool esc   = false;
    for (std::size_t i = 0; i < blk.size(); ++i)
    {
        const char c = blk[i];
        if (inQ)
        {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') inQ = false;
            continue;
        }
        if (c == '"') { inQ = true; continue; }
        if (c == '(')
        {
            if (depth == 1)
            {
                const std::size_t childEnd = FindBalancedSExprEnd(blk, i);
                if (childEnd == std::string_view::npos) break;
                const std::string_view child = blk.substr(i, childEnd - i);

                if (child.rfind("(extends ", 0) == 0)
                {
                    (void)ExtractFirstQuotedString(child, 8, extendsTarget);
                }
                else if (child.rfind("(pin_names", 0) == 0)
                {
                    if (HasTopLevelHideFlag(child)) aOutGeom.hidePinNames = true;
                }
                else if (child.rfind("(pin_numbers", 0) == 0)
                {
                    if (HasTopLevelHideFlag(child)) aOutGeom.hidePinNumbers = true;
                }
                else if (child.rfind("(property ", 0) == 0)
                {
                    std::string pKey, pVal;
                    std::size_t afterKey = 0;
                    if (ExtractFirstQuotedString(child, 9, pKey, &afterKey) &&
                        ExtractFirstQuotedString(child, afterKey, pVal))
                    {
                        if (pKey == "Reference" && !pVal.empty()) aOutSpec.reference_prefix = pVal;
                        else if (pKey == "Value" && !pVal.empty()) aOutSpec.default_value = pVal;
                    }
                }
                else if (child.rfind("(symbol ", 0) == 0)
                {
                    std::string subName;
                    int unitIdx = 1, styleIdx = 1;
                    if (ExtractFirstQuotedString(child, 7, subName) &&
                        ParseStrictSubSymbolUnitStyle(subName, unitIdx, styleIdx) &&
                        styleIdx != 2)  // Ignore DeMorgan alternate body (style 2)
                    {
                        // Walk primitives inside this sub-symbol at sub-depth == 1
                        int  sd = 0;
                        bool sq = false, se = false;
                        for (std::size_t j = 0; j < child.size(); ++j)
                        {
                            const char sc = child[j];
                            if (sq)
                            {
                                if (se) se = false;
                                else if (sc == '\\') se = true;
                                else if (sc == '"') sq = false;
                                continue;
                            }
                            if (sc == '"') { sq = true; continue; }
                            if (sc == '(')
                            {
                                if (sd == 1)
                                {
                                    const std::size_t itemEnd = FindBalancedSExprEnd(child, j);
                                    if (itemEnd == std::string_view::npos) break;
                                    const std::string_view item = child.substr(j, itemEnd - j);

                                    if (item.rfind("(rectangle", 0) == 0)
                                    {
                                        RealKiCadSymRect r;
                                        r.unit     = unitIdx;
                                        r.fillType = ParseSExprFillType(item);
                                        if (ParseTwoDoublesAfterTag(item, "(start ", r.x1, r.y1) &&
                                            ParseTwoDoublesAfterTag(item, "(end ", r.x2, r.y2))
                                        {
                                            aOutGeom.rects.push_back(r);
                                        }
                                    }
                                    else if (item.rfind("(polyline", 0) == 0)
                                    {
                                        RealKiCadSymPolyline pl;
                                        pl.unit     = unitIdx;
                                        pl.fillType = ParseSExprFillType(item);
                                        std::size_t xp = 0;
                                        while ((xp = item.find("(xy ", xp)) != std::string_view::npos)
                                        {
                                            double x = 0.0, y = 0.0;
                                            std::istringstream iss{std::string(item.substr(xp + 4, (std::min<std::size_t>)(48, item.size() - xp - 4)))};
                                            if (iss >> x >> y) pl.pts.emplace_back(x, y);
                                            xp += 4;
                                        }
                                        if (pl.pts.size() >= 2) aOutGeom.polylines.push_back(std::move(pl));
                                    }
                                    else if (item.rfind("(circle", 0) == 0)
                                    {
                                        RealKiCadSymCircle cir;
                                        cir.unit     = unitIdx;
                                        cir.fillType = ParseSExprFillType(item);
                                        if (ParseTwoDoublesAfterTag(item, "(center ", cir.cx, cir.cy) &&
                                            ParseOneDoubleAfterTag(item, "(radius ", cir.r) && cir.r > 0.0)
                                        {
                                            aOutGeom.circles.push_back(cir);
                                        }
                                    }
                                    else if (item.rfind("(arc", 0) == 0)
                                    {
                                        RealKiCadSymArc arc;
                                        arc.unit     = unitIdx;
                                        arc.fillType = ParseSExprFillType(item);
                                        if (ParseTwoDoublesAfterTag(item, "(start ", arc.sx, arc.sy) &&
                                            ParseTwoDoublesAfterTag(item, "(mid ", arc.mx, arc.my) &&
                                            ParseTwoDoublesAfterTag(item, "(end ", arc.ex, arc.ey))
                                        {
                                            aOutGeom.arcs.push_back(arc);
                                        }
                                    }
                                    else if (item.rfind("(text ", 0) == 0 && unitIdx >= 1)
                                    {
                                        std::string ut;
                                        if (ExtractFirstQuotedString(item, 5, ut) && !ut.empty() && ut.size() <= 32)
                                        {
                                            if (aOutSpec.unit_names.size() < static_cast<std::size_t>(unitIdx))
                                                aOutSpec.unit_names.resize(static_cast<std::size_t>(unitIdx));
                                            if (aOutSpec.unit_names[static_cast<std::size_t>(unitIdx - 1)].empty())
                                                aOutSpec.unit_names[static_cast<std::size_t>(unitIdx - 1)] = ut;
                                        }
                                    }
                                    else if (item.rfind("(pin ", 0) == 0)
                                    {
                                        RealKiCadSymPin pin;
                                        pin.unit   = unitIdx;
                                        pin.hidden = HasTopLevelHideFlag(item);
                                        std::string pinSide = "left";
                                        if (const std::size_t ap = item.find("(at "); ap != std::string_view::npos)
                                        {
                                            std::istringstream iss{std::string(item.substr(ap + 4, (std::min<std::size_t>)(48, item.size() - ap - 4)))};
                                            double ax = 0.0, ay = 0.0, ang = 0.0;
                                            if (iss >> ax >> ay)
                                            {
                                                (void)(iss >> ang);
                                                pin.x      = ax;
                                                pin.y      = ay;
                                                pin.angDeg = ang;
                                                const int ai = ((static_cast<int>(std::lround(ang)) % 360) + 360) % 360;
                                                if (ai == 180) pinSide = "right";
                                                else if (ai == 270) pinSide = "top";
                                                else if (ai == 90) pinSide = "bottom";
                                                else pinSide = "left";
                                            }
                                        }
                                        (void)ParseOneDoubleAfterTag(item, "(length ", pin.length);
                                        if (const std::size_t np = item.find("(name "); np != std::string_view::npos)
                                            (void)ExtractFirstQuotedString(item, np + 5, pin.name);
                                        if (const std::size_t up = item.find("(number "); up != std::string_view::npos)
                                            (void)ExtractFirstQuotedString(item, up + 7, pin.number);

                                        aOutGeom.pins.push_back(pin);
                                        if (!pin.number.empty() || !pin.name.empty())
                                        {
                                            aOutSpec.pins.push_back({pin.number,
                                                                     pin.name.empty() ? pin.number : pin.name,
                                                                     "passive",
                                                                     pinSide,
                                                                     std::max(1, unitIdx)});
                                        }
                                    }
                                    j = itemEnd - 1;
                                    continue;
                                }
                                ++sd;
                            }
                            else if (sc == ')')
                            {
                                --sd;
                            }
                        }
                    }
                }
                i = childEnd - 1;
                continue;
            }
            ++depth;
        }
        else if (c == ')')
        {
            --depth;
        }
    }

    const bool hasAnyGeom = !aOutGeom.pins.empty() || !aOutGeom.rects.empty() ||
                            !aOutGeom.polylines.empty() || !aOutGeom.circles.empty() || !aOutGeom.arcs.empty();
    if (!hasAnyGeom && !extendsTarget.empty())
    {
        const std::string keepRef = aOutSpec.reference_prefix;
        const std::string keepVal = aOutSpec.default_value;
        if (ParseKiCadSymBlockFromContent(content, extendsTarget, aOutSpec, aOutGeom, aExtendsDepth + 1))
        {
            aOutSpec.name             = aTargetSymName;
            if (!keepRef.empty()) aOutSpec.reference_prefix = keepRef;
            if (!keepVal.empty()) aOutSpec.default_value    = keepVal;
            return true;
        }
    }
    aOutGeom.valid = hasAnyGeom;
    return hasAnyGeom;
}

bool TryParseKiCadSymFileForPreview(const std::string&      aSymLibPathUtf8,
                                    const std::string&      aTargetSymName,
                                    agent::SynthSymbolSpec& aOutSpec,
                                    RealKiCadSymbolGeom&    aOutGeom)
{
    if (aSymLibPathUtf8.empty() || aTargetSymName.empty()) return false;

    std::error_code ec;
    const auto      symPath    = std::filesystem::u8path(aSymLibPathUtf8);
    const auto      fSize      = std::filesystem::file_size(symPath, ec);
    if (ec || fSize == 0) return false;
    const auto      fMtime     = std::filesystem::last_write_time(symPath, ec);
    const auto      mtimeTicks = (!ec) ? static_cast<std::int64_t>(fMtime.time_since_epoch().count()) : 0;

    struct ParsedSymCacheEntry
    {
        std::uint64_t          sizeBytes  = 0;
        std::int64_t           mtimeTicks = 0;
        bool                   ok         = false;
        agent::SynthSymbolSpec spec;
        RealKiCadSymbolGeom    geom;
    };
    struct SymFileCacheEntry
    {
        std::string   path;
        std::uint64_t sizeBytes  = 0;
        std::int64_t  mtimeTicks = 0;
        std::string   content;
    };
    static std::mutex                                              s_symCacheMutex;
    static std::unordered_map<std::string, ParsedSymCacheEntry>    s_parsedSymCache;
    static std::vector<SymFileCacheEntry>                          s_fileContentCache;

    const std::string cacheKey = aSymLibPathUtf8 + "|" + aTargetSymName;
    {
        std::lock_guard<std::mutex> lk(s_symCacheMutex);
        if (auto it = s_parsedSymCache.find(cacheKey);
            it != s_parsedSymCache.end() &&
            it->second.sizeBytes == static_cast<std::uint64_t>(fSize) &&
            it->second.mtimeTicks == mtimeTicks)
        {
            if (it->second.ok)
            {
                aOutSpec = it->second.spec;
                aOutGeom = it->second.geom;
            }
            return it->second.ok;
        }
    }

    std::string content;
    {
        std::lock_guard<std::mutex> lk(s_symCacheMutex);
        for (const auto& fc : s_fileContentCache)
        {
            if (fc.path == aSymLibPathUtf8 &&
                fc.sizeBytes == static_cast<std::uint64_t>(fSize) &&
                fc.mtimeTicks == mtimeTicks)
            {
                content = fc.content;
                break;
            }
        }
    }

    if (content.empty())
    {
        std::ifstream ifs(symPath, std::ios::binary);
        if (!ifs.is_open()) return false;
        content.resize(static_cast<size_t>(fSize));
        ifs.read(content.data(), static_cast<std::streamsize>(fSize));
        const std::streamsize got = ifs.gcount();
        if (got <= 0) return false;
        content.resize(static_cast<size_t>(got));

        // Cache up to 4 recently accessed .kicad_sym library files (<= 24 MB each) in RAM
        if (content.size() <= 24u * 1024u * 1024u)
        {
            std::lock_guard<std::mutex> lk(s_symCacheMutex);
            s_fileContentCache.erase(
                std::remove_if(s_fileContentCache.begin(), s_fileContentCache.end(),
                               [&](const SymFileCacheEntry& e) { return e.path == aSymLibPathUtf8; }),
                s_fileContentCache.end());
            if (s_fileContentCache.size() >= 4)
            {
                s_fileContentCache.erase(s_fileContentCache.begin());
            }
            s_fileContentCache.push_back(
                {aSymLibPathUtf8, static_cast<std::uint64_t>(fSize), mtimeTicks, content});
        }
    }

    const bool ok = ParseKiCadSymBlockFromContent(content, aTargetSymName, aOutSpec, aOutGeom, 0);
    {
        std::lock_guard<std::mutex> lk(s_symCacheMutex);
        if (s_parsedSymCache.size() > 128)
        {
            s_parsedSymCache.clear();
        }
        s_parsedSymCache[cacheKey] = {static_cast<std::uint64_t>(fSize), mtimeTicks, ok, aOutSpec, aOutGeom};
    }
    return ok;
}

bool IsBuiltinStandardSymLibNick(std::string_view libNick)
{
    return libNick == "LX_SYM_Passive" || libNick == "LX_SYM_Discrete" ||
           libNick == "LX_SYM_PowerIC" || libNick == "LX_SYM_MCU_MPU" || libNick == "LX_SYM_MCU" ||
           libNick == "LX_SYM_Analog_Logic" || libNick == "LX_SYM_Analog" ||
           libNick == "LX_SYM_Conn_Mech" || libNick == "LX_SYM_Connector" ||
           libNick == "LX_SYM_PowerNet" || libNick == "LX_SYM_Power";
}

}  // namespace

int PartSymbolPreviewCanvas::SetPartSymbol(const library::PartRecord* aPart,
                                           int                        aActiveUnit,
                                           const std::string&         aSymLibPathUtf8)
{
    m_spec           = agent::SynthSymbolSpec{};
    m_realGeom       = RealKiCadSymbolGeom{};
    m_hasSpec        = false;
    m_hasRealGeom    = false;
    m_missingDiskSym = false;
    m_partValue      = aPart ? aPart->value : std::string();
    m_partCategory   = aPart ? aPart->category : std::string();
    m_partSpecs      = aPart ? aPart->specs : std::string();
    m_symbolIdLabel  = aPart ? aPart->symbol_lib_id : std::string();
    m_activeUnit     = std::max(1, aActiveUnit);
    m_maxUnits       = 1;

    if (aPart)
    {
        std::string libNick;
        std::string symName = aPart->symbol_lib_id;
        if (const std::size_t col = symName.rfind(':'); col != std::string::npos)
        {
            libNick = symName.substr(0, col);
            symName = symName.substr(col + 1);
        }

        const bool isBuiltinLib = IsBuiltinStandardSymLibNick(libNick);

        // STRICT FIDELITY RULE:
        // For ALL user / project-ingested / LCSC / AI symbols (anything outside the 7 builtin LX_SYM_* libs),
        // ALWAYS parse and render the REAL .kicad_sym vector geometry from disk first!
        if (!isBuiltinLib && !aSymLibPathUtf8.empty() && !symName.empty() &&
            TryParseKiCadSymFileForPreview(aSymLibPathUtf8, symName, m_spec, m_realGeom))
        {
            m_hasSpec     = true;
            m_hasRealGeom = m_realGeom.valid;
        }
        else
        {
            // Upgrade legacy diode symbol name automatically for builtin Schottky parts
            std::string lookupName = symName;
            const std::string lowAll = LowerAscii(aPart->title + " " + aPart->specs + " " + aPart->keywords);
            if (isBuiltinLib && LowerAscii(lookupName) == "d" &&
                (lowAll.find("肖特基") != std::string::npos || lowAll.find("schottky") != std::string::npos))
            {
                lookupName = "D_Schottky";
            }

            if (isBuiltinLib && !lookupName.empty() && agent::TryBuildBuiltinSymbolSpec(lookupName, m_spec))
            {
                m_hasSpec = true;
            }
            else if (isBuiltinLib && !aPart->mpn.empty() && agent::TryBuildBuiltinSymbolSpec(aPart->mpn, m_spec))
            {
                m_hasSpec = true;
            }
            else if (!aSymLibPathUtf8.empty() && !symName.empty() &&
                     TryParseKiCadSymFileForPreview(aSymLibPathUtf8, symName, m_spec, m_realGeom))
            {
                m_hasSpec     = true;
                m_hasRealGeom = m_realGeom.valid;
            }
            else if (!isBuiltinLib && !symName.empty() && aSymLibPathUtf8.empty() &&
                     agent::TryBuildBuiltinSymbolSpec(lookupName, m_spec))
            {
                m_hasSpec = true;
            }
            else if (isBuiltinLib &&
                     (aPart->category == "resistor" || aPart->category == "capacitor" ||
                      aPart->category == "inductor" || aPart->category == "discrete"))
            {
                m_spec.name             = !symName.empty() ? symName : aPart->value;
                m_spec.default_value    = aPart->value;
                m_spec.reference_prefix = (aPart->category == "resistor") ? "R"
                                          : (aPart->category == "capacitor") ? "C"
                                          : (aPart->category == "inductor") ? "L" : "D";
                if (aPart->category == "resistor") m_spec.archetype = "resistor";
                else if (aPart->category == "capacitor") m_spec.archetype = "capacitor";
                else if (aPart->category == "inductor") m_spec.archetype = "inductor";
                else
                {
                    if (lowAll.find("led") != std::string::npos) m_spec.archetype = "led";
                    else if (lowAll.find("肖特基") != std::string::npos || lowAll.find("schottky") != std::string::npos) m_spec.archetype = "schottky";
                    else if (lowAll.find("tvs") != std::string::npos || lowAll.find("esd") != std::string::npos) m_spec.archetype = "tvs";
                    else if (lowAll.find("nmos") != std::string::npos) m_spec.archetype = "nmos";
                    else if (lowAll.find("pmos") != std::string::npos) m_spec.archetype = "pmos";
                    else if (lowAll.find("npn") != std::string::npos) m_spec.archetype = "npn";
                    else if (lowAll.find("pnp") != std::string::npos) m_spec.archetype = "pnp";
                    else m_spec.archetype = "diode";
                }
                m_hasSpec = true;
            }
            else
            {
                // Honest diagnostic — NEVER fabricate fake `1 IN | OUT 2` for an unparsed real symbol!
                m_spec.name          = !symName.empty() ? symName : aPart->value;
                m_spec.default_value = aPart->value;
                m_hasSpec            = true;
                m_missingDiskSym     = true;
            }
        }

        for (const auto& p : m_spec.pins)
            m_maxUnits = std::max(m_maxUnits, std::max(1, p.unit));
        for (const auto& p : m_realGeom.pins)
            if (p.unit >= 1) m_maxUnits = std::max(m_maxUnits, p.unit);
        if (m_activeUnit > m_maxUnits) m_activeUnit = 1;
    }
    invalidateFrameCache();
    return m_maxUnits;
}

int PartSymbolPreviewCanvas::SetSymbolById(const std::string& aSymbolIdOrName,
                                           const std::string& aDisplayVal,
                                           int                aActiveUnit,
                                           const std::string& aSymLibPathUtf8)
{
    library::PartRecord synthetic;
    synthetic.symbol_lib_id = aSymbolIdOrName;
    synthetic.value         = aDisplayVal;
    if (synthetic.value.empty())
    {
        const size_t col = aSymbolIdOrName.rfind(':');
        synthetic.value  = (col == std::string::npos) ? aSymbolIdOrName : aSymbolIdOrName.substr(col + 1);
    }
    const std::string low = LowerAscii(aSymbolIdOrName);
    if (low.find("passive:r") != std::string::npos || low == "r") synthetic.category = "resistor";
    else if (low.find("passive:c") != std::string::npos || low == "c") synthetic.category = "capacitor";
    else if (low.find("passive:l") != std::string::npos || low.find(":fb") != std::string::npos) synthetic.category = "inductor";
    else if (low.find("discrete") != std::string::npos) synthetic.category = "discrete";
    else if (low.find("poweric") != std::string::npos) synthetic.category = "power_ic";
    else if (low.find("mcu") != std::string::npos) synthetic.category = "mcu_mpu";
    else if (low.find("conn") != std::string::npos) synthetic.category = "connector_mech";
    return SetPartSymbol(&synthetic, aActiveUnit, aSymLibPathUtf8);
}

void PartSymbolPreviewCanvas::ApplyTheme(bool aDark)
{
    if (m_dark != aDark)
    {
        m_dark = aDark;
        invalidateFrameCache();
    }
    else
    {
        Refresh(false);
    }
}

void PartSymbolPreviewCanvas::paintRealKiCadSymbol(wxGraphicsContext& gc, const wxSize& sz, const wxColour& bg)
{
    constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;
    const wxColour strokeC = m_dark ? wxColour(242, 114, 106) : wxColour(164, 28, 28);
    const wxColour fillC   = m_dark ? wxColour(38, 30, 32) : wxColour(255, 250, 236);
    const wxColour pinC    = m_dark ? wxColour(244, 146, 128) : wxColour(168, 42, 36);
    const wxColour txtFg   = m_dark ? wxColour(226, 232, 240) : wxColour(28, 44, 68);
    const wxColour numFg   = m_dark ? wxColour(148, 163, 184) : wxColour(100, 116, 139);
    const wxColour refFg   = m_dark ? wxColour(118, 186, 255) : wxColour(22, 92, 198);

    auto unitVisible = [this](int u) -> bool { return u == 0 || u == m_activeUnit; };

    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    auto expand = [&](double x, double y) {
        minX = (std::min)(minX, x);
        maxX = (std::max)(maxX, x);
        minY = (std::min)(minY, y);
        maxY = (std::max)(maxY, y);
    };

    for (const auto& r : m_realGeom.rects)
        if (unitVisible(r.unit)) { expand(r.x1, r.y1); expand(r.x2, r.y2); }
    for (const auto& pl : m_realGeom.polylines)
        if (unitVisible(pl.unit))
            for (const auto& pt : pl.pts) expand(pt.first, pt.second);
    for (const auto& c : m_realGeom.circles)
        if (unitVisible(c.unit)) { expand(c.cx - c.r, c.cy - c.r); expand(c.cx + c.r, c.cy + c.r); }
    for (const auto& a : m_realGeom.arcs)
        if (unitVisible(a.unit)) { expand(a.sx, a.sy); expand(a.mx, a.my); expand(a.ex, a.ey); }

    std::vector<const RealKiCadSymPin*> activePins;
    activePins.reserve(m_realGeom.pins.size());
    for (const auto& p : m_realGeom.pins)
    {
        if (!unitVisible(p.unit)) continue;
        activePins.push_back(&p);
        const double rad = p.angDeg * kDeg2Rad;
        const double ex  = p.x + p.length * std::cos(rad);
        const double ey  = p.y + p.length * std::sin(rad);
        expand(p.x, p.y);
        expand(ex, ey);
    }

    if (minX > maxX || minY > maxY)
    {
        minX = -5.0; maxX = 5.0; minY = -5.0; maxY = 5.0;
    }

    const double worldW = (std::max)(1.0, maxX - minX);
    const double worldH = (std::max)(1.0, maxY - minY);
    const double padTop = FromDIP(26);
    const double padBot = FromDIP(20);
    const double padX   = FromDIP(m_compact ? 14 : 22);
    const double availW = (std::max)(24.0, static_cast<double>(sz.x) - padX * 2.0);
    const double availH = (std::max)(24.0, static_cast<double>(sz.y) - padTop - padBot);
    const double scale  = (std::min)(availW / worldW, availH / worldH) * m_zoom;
    const double wCx    = (minX + maxX) * 0.5;
    const double wCy    = (minY + maxY) * 0.5;
    const double sCx    = sz.x * 0.5 + m_panX;
    const double sCy    = padTop + availH * 0.5 + m_panY;

    // KiCad schematic coordinates: +X right, +Y UP -> screen +X right, +Y DOWN
    auto toSX = [&](double kx) -> double { return sCx + (kx - wCx) * scale; };
    auto toSY = [&](double ky) -> double { return sCy - (ky - wCy) * scale; };

    gc.PushState();
    const double clipW = (std::max)(1.0, static_cast<double>(sz.x) - FromDIP(4));
    const double clipH = (std::max)(1.0, static_cast<double>(sz.y) - padTop - padBot + FromDIP(4));
    gc.Clip(FromDIP(2), padTop - FromDIP(2), clipW, clipH);

    auto setFillAndPen = [&](int fillType, double strokeW = 1.55) {
        if (fillType == 1) gc.SetBrush(wxBrush(fillC));
        else if (fillType == 2) gc.SetBrush(wxBrush(strokeC));
        else gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.SetPen(wxPen(strokeC, strokeW));
    };

    // 1. Rectangles (draw filled backgrounds first so lines/pins layer cleanly on top)
    for (const auto& r : m_realGeom.rects)
    {
        if (!unitVisible(r.unit)) continue;
        const double sx1 = toSX(r.x1), sy1 = toSY(r.y1);
        const double sx2 = toSX(r.x2), sy2 = toSY(r.y2);
        const double rx = (std::min)(sx1, sx2);
        const double ry = (std::min)(sy1, sy2);
        const double rw = std::abs(sx2 - sx1);
        const double rh = std::abs(sy2 - sy1);
        setFillAndPen(r.fillType, 1.55);
        gc.DrawRectangle(rx, ry, rw, rh);
    }

    // 2. Polylines
    for (const auto& pl : m_realGeom.polylines)
    {
        if (!unitVisible(pl.unit) || pl.pts.size() < 2) continue;
        wxGraphicsPath path = gc.CreatePath();
        path.MoveToPoint(toSX(pl.pts[0].first), toSY(pl.pts[0].second));
        for (std::size_t k = 1; k < pl.pts.size(); ++k)
            path.AddLineToPoint(toSX(pl.pts[k].first), toSY(pl.pts[k].second));
        if (pl.fillType != 0) path.CloseSubpath();
        setFillAndPen(pl.fillType, 1.55);
        if (pl.fillType != 0) gc.FillPath(path);
        gc.StrokePath(path);
    }

    // 3. Circles
    for (const auto& c : m_realGeom.circles)
    {
        if (!unitVisible(c.unit)) continue;
        const double sr = (std::max)(1.0, c.r * scale);
        setFillAndPen(c.fillType, 1.55);
        gc.DrawEllipse(toSX(c.cx) - sr, toSY(c.cy) - sr, sr * 2.0, sr * 2.0);
    }

    // 4. 3-Point Arcs (exact circumcenter in screen coords)
    for (const auto& a : m_realGeom.arcs)
    {
        if (!unitVisible(a.unit)) continue;
        const double x1 = toSX(a.sx), y1 = toSY(a.sy);
        const double x2 = toSX(a.mx), y2 = toSY(a.my);
        const double x3 = toSX(a.ex), y3 = toSY(a.ey);
        const double d  = 2.0 * (x1 * (y2 - y3) + x2 * (y3 - y1) + x3 * (y1 - y2));
        setFillAndPen(a.fillType, 1.55);
        if (std::abs(d) < 1e-4)
        {
            wxGraphicsPath path = gc.CreatePath();
            path.MoveToPoint(x1, y1);
            path.AddLineToPoint(x2, y2);
            path.AddLineToPoint(x3, y3);
            gc.StrokePath(path);
        }
        else
        {
            const double ux = ((x1 * x1 + y1 * y1) * (y2 - y3) +
                               (x2 * x2 + y2 * y2) * (y3 - y1) +
                               (x3 * x3 + y3 * y3) * (y1 - y2)) / d;
            const double uy = ((x1 * x1 + y1 * y1) * (x3 - x2) +
                               (x2 * x2 + y2 * y2) * (x1 - x3) +
                               (x3 * x3 + y3 * y3) * (x2 - x1)) / d;
            const double r = std::hypot(x1 - ux, y1 - uy);
            if (r > 0.5 && r < 20000.0)
            {
                const double a1 = std::atan2(y1 - uy, x1 - ux);
                const double a2 = std::atan2(y2 - uy, x2 - ux);
                const double a3 = std::atan2(y3 - uy, x3 - ux);
                constexpr double kTwoPi = 2.0 * 3.14159265358979323846;
                auto normPos = [&](double ang) {
                    while (ang < 0.0) ang += kTwoPi;
                    while (ang >= kTwoPi) ang -= kTwoPi;
                    return ang;
                };
                const double dMidCw = normPos(a2 - a1);
                const double dEndCw = normPos(a3 - a1);
                const bool clockwise = (dMidCw <= dEndCw);
                wxGraphicsPath path = gc.CreatePath();
                path.AddArc(ux, uy, r, a1, a3, clockwise);
                if (a.fillType != 0) gc.FillPath(path);
                gc.StrokePath(path);
            }
            else
            {
                gc.StrokeLine(x1, y1, x2, y2);
                gc.StrokeLine(x2, y2, x3, y3);
            }
        }
    }

    // 5. Compute minimum screen spacing among active pins so dense connectors (35P / 90P) stay crisp!
    double minPinDistPx = 1e9;
    if (activePins.size() >= 2)
    {
        for (std::size_t i = 0; i < activePins.size(); ++i)
        {
            const double x1 = toSX(activePins[i]->x);
            const double y1 = toSY(activePins[i]->y);
            for (std::size_t j = i + 1; j < activePins.size(); ++j)
            {
                const double dist = std::hypot(x1 - toSX(activePins[j]->x), y1 - toSY(activePins[j]->y));
                if (dist > 0.25) minPinDistPx = (std::min)(minPinDistPx, dist);
            }
        }
    }
    if (minPinDistPx > 1e8) minPinDistPx = 24.0;

    const double leadStroke = (minPinDistPx < 4.0) ? 0.9 : (minPinDistPx < 7.0 ? 1.1 : 1.4);
    const double dotR       = (minPinDistPx < 4.0) ? 1.0 : (minPinDistPx < 7.0 ? 1.5 : 2.1);

    int labelStride = 1;
    if (minPinDistPx < FromDIP(4)) labelStride = 10;
    else if (minPinDistPx < FromDIP(6)) labelStride = 5;
    else if (minPinDistPx < FromDIP(8)) labelStride = 2;

    wxFont pinF = GetFont();
    pinF.SetPointSize((minPinDistPx < FromDIP(10) || m_compact) ? 6 : 7);
    wxFont numF = GetFont();
    numF.SetPointSize(6);

    // 6. Draw EVERY SINGLE PIN lead + terminal dot (ZERO truncation!)
    for (std::size_t idx = 0; idx < activePins.size(); ++idx)
    {
        const auto& p = *activePins[idx];
        const double rad = p.angDeg * kDeg2Rad;
        const double bx  = p.x + p.length * std::cos(rad);
        const double by  = p.y + p.length * std::sin(rad);
        const double sx0 = toSX(p.x), sy0 = toSY(p.y);
        const double sx1 = toSX(bx),  sy1 = toSY(by);

        const bool isHi = (!m_highlightPinNum.empty() && LowerAscii(p.number) == LowerAscii(m_highlightPinNum));
        const wxColour pLineCol = isHi ? wxColour(56, 189, 248) : (p.hidden ? numFg : pinC);
        gc.SetPen(wxPen(pLineCol, isHi ? (leadStroke + 1.2) : leadStroke));
        gc.StrokeLine(sx0, sy0, sx1, sy1);

        gc.SetBrush(wxBrush(isHi ? wxColour(56, 189, 248) : bg));
        gc.SetPen(wxPen(pLineCol, std::max(0.8, leadStroke * 0.85)));
        const double rDot = isHi ? (dotR + 1.5) : dotR;
        gc.DrawEllipse(sx0 - rDot, sy0 - rDot, rDot * 2.0, rDot * 2.0);

        const bool drawLabel = (labelStride == 1) || (idx == 0) || (idx + 1 == activePins.size()) ||
                               (idx % static_cast<std::size_t>(labelStride) == 0);
        if (!drawLabel || p.hidden) continue;

        const int ai = ((static_cast<int>(std::lround(p.angDeg)) % 360) + 360) % 360;

        // Pin Number (outside along the lead)
        if (!m_realGeom.hidePinNumbers && !p.number.empty() && p.number != "~")
        {
            gc.SetFont(numF, numFg);
            const wxString nStr = wxString::FromUTF8(p.number);
            double nw = 0, nh = 0, nd = 0, ne = 0;
            gc.GetTextExtent(nStr, &nw, &nh, &nd, &ne);
            const double mx = (sx0 + sx1) * 0.5;
            const double my = (sy0 + sy1) * 0.5;
            if (ai == 0 || ai == 180)
                gc.DrawText(nStr, mx - nw * 0.5, my - nh - 1.0);
            else
                gc.DrawText(nStr, mx + 2.0, my - nh * 0.5);
        }

        // Pin Name (inside near body end — only when legible)
        if (!m_realGeom.hidePinNames && !p.name.empty() && p.name != "~" &&
            (minPinDistPx >= FromDIP(5) || activePins.size() <= 16))
        {
            gc.SetFont(pinF, txtFg);
            const wxString nm = wxString::FromUTF8(p.name);
            double tw = 0, th = 0, td = 0, te = 0;
            gc.GetTextExtent(nm, &tw, &th, &td, &te);
            if (ai == 0)       gc.DrawText(nm, sx1 + FromDIP(3), sy1 - th * 0.5);
            else if (ai == 180) gc.DrawText(nm, sx1 - tw - FromDIP(3), sy1 - th * 0.5);
            else if (ai == 270) gc.DrawText(nm, sx1 - tw * 0.5, sy1 + FromDIP(2));
            else                gc.DrawText(nm, sx1 - tw * 0.5, sy1 - th - FromDIP(2));
        }
    }
    gc.PopState();

    // Optional DNP / NC red diagonal cross + crisp NC stamp
    if (m_dnpOverlay)
    {
        const double x0 = FromDIP(18);
        const double y0 = padTop + FromDIP(6);
        const double x1 = sz.x - FromDIP(18);
        const double y1 = sz.y - padBot - FromDIP(6);
        if (x1 > x0 + FromDIP(12) && y1 > y0 + FromDIP(12))
        {
            gc.SetPen(wxPen(wxColour(220, 38, 38, 210), 2.2, wxPENSTYLE_SHORT_DASH));
            gc.StrokeLine(x0, y0, x1, y1);
            gc.StrokeLine(x1, y0, x0, y1);

            const double bw = FromDIP(34);
            const double bh = FromDIP(18);
            const double bx = (x0 + x1 - bw) * 0.5;
            const double by = (y0 + y1 - bh) * 0.5;
            gc.SetBrush(wxBrush(wxColour(220, 38, 38, 238)));
            gc.SetPen(*wxTRANSPARENT_PEN);
            gc.DrawRoundedRectangle(bx, by, bw, bh, FromDIP(4));

            wxFont ncF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.5);
            gc.SetFont(ncF, wxColour(255, 255, 255));
            double nw = 0.0, nh = 0.0, nd = 0.0, ne = 0.0;
            gc.GetTextExtent(wxS("NC"), &nw, &nh, &nd, &ne);
            gc.DrawText(wxS("NC"), bx + (bw - nw) * 0.5, by + (bh - nh) * 0.5);
        }
    }

    // 7. Bottom-left concise pin count
    {
        gc.SetFont(numF, numFg);
        const std::string foot = std::to_string(activePins.size()) + "P" +
                                 (m_maxUnits > 1 ? (" / 共 " + std::to_string(m_realGeom.pins.size()) + "P") : "");
        gc.DrawText(wxString::FromUTF8(foot), FromDIP(8), sz.y - FromDIP(16));
    }
    paintZoomControls(gc, sz);
}

void PartSymbolPreviewCanvas::onPaint(wxPaintEvent&)
{
    wxPaintDC    paintDc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 4 || sz.y <= 4) return;

    if (!m_frameCacheDirty && m_frameCache.IsOk())
    {
        const wxSize cachedSz = m_frameCache.GetSize();
        if (cachedSz == sz)
        {
            paintDc.DrawBitmap(m_frameCache, 0, 0, false);
            return;
        }
        if (!m_dragging)
        {
            wxMemoryDC srcDc(m_frameCache);
            paintDc.StretchBlit(0, 0, sz.x, sz.y, &srcDc, 0, 0, cachedSz.x, cachedSz.y);
            srcDc.SelectObject(wxNullBitmap);
            m_resizeSettleTimer.StartOnce(40);
            return;
        }
    }

    if (!m_frameCache.IsOk() || m_frameCache.GetSize() != sz)
        m_frameCache.Create(sz.x, sz.y, 24);
    if (!m_frameCache.IsOk()) return;

    wxMemoryDC dc(m_frameCache);
    struct CacheCommitGuard
    {
        wxMemoryDC& dc;
        wxPaintDC&  paintDc;
        wxBitmap&   bmp;
        bool&       dirty;
        long long&  stampMs;
        ~CacheCommitGuard()
        {
            dc.SelectObject(wxNullBitmap);
            dirty   = false;
            stampMs = wxGetLocalTimeMillis().GetValue();
            paintDc.DrawBitmap(bmp, 0, 0, false);
        }
    } commitGuard{dc, paintDc, m_frameCache, m_frameCacheDirty, m_lastVectorPaintMs};

    const wxColour bg      = m_dark ? wxColour(17, 22, 32) : wxColour(250, 251, 253);
    const wxColour borderC = m_dark ? wxColour(48, 56, 72) : wxColour(210, 218, 230);
    dc.SetBackground(wxBrush(bg));
    dc.Clear();

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    // Subtle schematic grid dots
    gc->SetBrush(wxBrush(m_dark ? wxColour(32, 40, 56) : wxColour(226, 232, 240)));
    gc->SetPen(*wxTRANSPARENT_PEN);
    const int step = FromDIP(14);
    for (int gx = step; gx < sz.x - 4; gx += step)
        for (int gy = step; gy < sz.y - 4; gy += step)
            gc->DrawEllipse(gx - 0.8, gy - 0.8, 1.6, 1.6);

    gc->SetPen(wxPen(borderC, 1.0));
    gc->SetBrush(*wxTRANSPARENT_BRUSH);
    gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

    if (!m_hasSpec) return;

    const wxColour strokeC = m_dark ? wxColour(242, 114, 106) : wxColour(164, 28, 28);
    const wxColour fillC   = m_dark ? wxColour(38, 30, 32) : wxColour(255, 250, 236);
    const wxColour pinC    = m_dark ? wxColour(244, 146, 128) : wxColour(168, 42, 36);
    const wxColour txtFg   = m_dark ? wxColour(226, 232, 240) : wxColour(28, 44, 68);
    const wxColour numFg   = m_dark ? wxColour(148, 163, 184) : wxColour(100, 116, 139);
    const wxColour refFg   = m_dark ? wxColour(118, 186, 255) : wxColour(22, 92, 198);

    // Top-left subtle pill badge
    wxFont badgeF = GetFont();
    badgeF.SetPointSize(7);
    badgeF.SetWeight(wxFONTWEIGHT_SEMIBOLD);
    std::string head = "符号";
    if (m_maxUnits > 1)
        head += " · " + std::string(1, static_cast<char>('A' + m_activeUnit - 1)) + "/" + std::to_string(m_maxUnits);
    DrawPillBadge(*gc, badgeF, wxString::FromUTF8(head),
                  FromDIP(7), FromDIP(6), FromDIP(16),
                  m_dark ? wxColour(30, 41, 59, 220) : wxColour(238, 242, 248),
                  m_dark ? wxColour(56, 70, 92) : wxColour(203, 213, 225),
                  refFg, FromDIP(5));

    if (m_hasRealGeom)
    {
        paintRealKiCadSymbol(*gc, sz, bg);
        return;
    }
    paintZoomControls(*gc, sz);

    if (m_missingDiskSym)
    {
        wxFont titleF = GetFont();
        titleF.SetPointSize(m_compact ? 8 : 9);
        titleF.SetWeight(wxFONTWEIGHT_BOLD);
        gc->SetFont(titleF, m_dark ? wxColour(251, 191, 36) : wxColour(180, 83, 9));
        const wxString t1 = wxString::FromUTF8("未解析到符号文件");
        double tw = 0, th = 0, td = 0, te = 0;
        gc->GetTextExtent(t1, &tw, &th, &td, &te);
        gc->DrawText(t1, (sz.x - tw) * 0.5, sz.y * 0.48 - th * 0.5);
        return;
    }

    const double cx   = sz.x * 0.5 + m_panX;
    const double cy   = sz.y * 0.53 + m_panY;
    const double unit = (std::min)(static_cast<double>(sz.x), static_cast<double>(sz.y)) * 0.068 * m_zoom;

    const std::string arch = LowerAscii(m_spec.archetype);

    auto drawRefVal = [&](double topY, double botY) {
        wxFont rf = GetFont();
        rf.SetPointSize(7);
        rf.SetWeight(wxFONTWEIGHT_BOLD);
        gc->SetFont(rf, refFg);
        const wxString rStr = wxString::FromUTF8((m_spec.reference_prefix.empty() ? "U" : m_spec.reference_prefix) + "?");
        double tw = 0, th = 0, td = 0, te = 0;
        gc->GetTextExtent(rStr, &tw, &th, &td, &te);
        gc->DrawText(rStr, cx - tw * 0.5, topY - th - FromDIP(2));

        wxFont vf = GetFont();
        vf.SetPointSize(7);
        gc->SetFont(vf, txtFg);
        const std::string vTxt = !m_partValue.empty() ? m_partValue : m_spec.default_value;
        const wxString    vStr = wxString::FromUTF8(vTxt);
        gc->GetTextExtent(vStr, &tw, &th, &td, &te);
        gc->DrawText(vStr, cx - tw * 0.5, botY + FromDIP(3));
    };

    auto drawTerminalDot = [&](double x, double y) {
        gc->SetBrush(wxBrush(bg));
        gc->SetPen(wxPen(pinC, 1.3));
        gc->DrawEllipse(x - 2.3, y - 2.3, 4.6, 4.6);
    };

    // 1. Resistor (Clean AD-style 3-peak sharp zigzag with bold stroke & short horizontal stubs)
    if (arch == "resistor")
    {
        const double w    = unit * 2.85;
        const double stub = unit * 0.72;
        const double h    = unit * 1.32;
        const double lead = unit * 1.55;
        gc->SetPen(wxPen(pinC, 1.8));
        gc->StrokeLine(cx - w - stub - lead, cy, cx - w - stub, cy);
        gc->StrokeLine(cx + w + stub, cy, cx + w + stub + lead, cy);
        drawTerminalDot(cx - w - stub - lead, cy);
        drawTerminalDot(cx + w + stub + lead, cy);

        wxGraphicsPath p = gc->CreatePath();
        p.MoveToPoint(cx - w - stub, cy);
        p.AddLineToPoint(cx - w, cy);
        // 3 sharp upper peaks + 3 lower valleys (matching user's AD resistor aesthetic)
        const int halfCycles = 6;
        for (int i = 0; i < halfCycles; ++i)
        {
            const double px = cx - w + (2.0 * w) * (static_cast<double>(i) + 0.5) / halfCycles;
            const double py = cy + ((i % 2 == 0) ? -h : h);
            p.AddLineToPoint(px, py);
        }
        p.AddLineToPoint(cx + w, cy);
        p.AddLineToPoint(cx + w + stub, cy);
        gc->SetPen(wxPen(strokeC, 2.2));
        gc->StrokePath(p);
        drawRefVal(cy - h - FromDIP(3), cy + h + FromDIP(2));
        return;
    }

    // 2. Capacitor (Compact crisp parallel plates)
    if (arch == "capacitor")
    {
        const double gap  = unit * 0.72;
        const double ph   = unit * 2.15;
        const double lead = unit * 3.2;
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx - gap - lead, cy, cx - gap, cy);
        gc->StrokeLine(cx + gap, cy, cx + gap + lead, cy);
        drawTerminalDot(cx - gap - lead, cy);
        drawTerminalDot(cx + gap + lead, cy);

        gc->SetPen(wxPen(strokeC, 2.2));
        gc->StrokeLine(cx - gap, cy - ph, cx - gap, cy + ph);
        gc->StrokeLine(cx + gap, cy - ph, cx + gap, cy + ph);
        drawRefVal(cy - ph - FromDIP(2), cy + ph + FromDIP(2));
        return;
    }

    // 2b. Polarized Aluminum Electrolytic Capacitor (Straight + plate, curved concave - arc, +/- marks & pin 1/2)
    if (arch == "capacitor_elec")
    {
        const double gap  = unit * 0.78;
        const double ph   = unit * 2.25;
        const double lead = unit * 3.2;
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx - gap - lead, cy, cx - gap, cy);
        gc->StrokeLine(cx + gap, cy, cx + gap + lead, cy);
        drawTerminalDot(cx - gap - lead, cy);
        drawTerminalDot(cx + gap + lead, cy);

        gc->SetPen(wxPen(strokeC, 2.3));
        gc->StrokeLine(cx - gap, cy - ph, cx - gap, cy + ph);

        // Concave negative arc curving outward to the right around (cx + gap, cy)
        const double arcEndDx = unit * 0.68;
        const double rArc     = (arcEndDx * arcEndDx + ph * ph) / (2.0 * arcEndDx);
        const double arcCx    = cx + gap + rArc;
        const double aTop     = std::atan2(-ph, cx + gap + arcEndDx - arcCx);
        const double aBot     = std::atan2( ph, cx + gap + arcEndDx - arcCx);
        wxGraphicsPath arcP   = gc->CreatePath();
        arcP.AddArc(arcCx, cy, rArc, aBot, aTop, true);
        gc->StrokePath(arcP);

        // Crisp + / - polarity symbols
        const double ps = unit * 0.56;
        const double py = cy - ph * 0.68;
        const double pxL = cx - gap - unit * 1.45;
        const double pxR = cx + gap + unit * 1.45;
        gc->SetPen(wxPen(strokeC, 1.6));
        gc->StrokeLine(pxL - ps, py, pxL + ps, py);
        gc->StrokeLine(pxL, py - ps, pxL, py + ps);
        gc->StrokeLine(pxR - ps, py, pxR + ps, py);

        wxFont nf = GetFont();
        nf.SetPointSize(6);
        gc->SetFont(nf, numFg);
        gc->DrawText(wxString::FromUTF8("1"), cx - gap - lead * 0.72, cy + FromDIP(2));
        gc->DrawText(wxString::FromUTF8("2"), cx + gap + lead * 0.56, cy + FromDIP(2));

        drawRefVal(cy - ph - FromDIP(2), cy + ph + FromDIP(2));
        return;
    }

    // 2c. Polarized Tantalum Capacitor (Hollow + plate, solid filled - bar, +/- marks & pin 1/2)
    if (arch == "capacitor_tant")
    {
        const double gap   = unit * 0.48;
        const double plateW = unit * 0.64;
        const double ph    = unit * 2.25;
        const double lead  = unit * 2.85;
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx - gap - plateW - lead, cy, cx - gap - plateW, cy);
        gc->StrokeLine(cx + gap + plateW, cy, cx + gap + plateW + lead, cy);
        drawTerminalDot(cx - gap - plateW - lead, cy);
        drawTerminalDot(cx + gap + plateW + lead, cy);

        gc->SetPen(wxPen(strokeC, 1.9));
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->DrawRectangle(cx - gap - plateW, cy - ph, plateW, ph * 2.0);
        gc->SetBrush(wxBrush(strokeC));
        gc->DrawRectangle(cx + gap, cy - ph, plateW, ph * 2.0);

        const double ps  = unit * 0.56;
        const double py  = cy - ph * 0.68;
        const double pxL = cx - gap - plateW - unit * 1.25;
        const double pxR = cx + gap + plateW + unit * 1.25;
        gc->SetPen(wxPen(strokeC, 1.6));
        gc->StrokeLine(pxL - ps, py, pxL + ps, py);
        gc->StrokeLine(pxL, py - ps, pxL, py + ps);
        gc->StrokeLine(pxR - ps, py, pxR + ps, py);

        wxFont nf = GetFont();
        nf.SetPointSize(6);
        gc->SetFont(nf, numFg);
        gc->DrawText(wxString::FromUTF8("1"), cx - gap - plateW - lead * 0.72, cy + FromDIP(2));
        gc->DrawText(wxString::FromUTF8("2"), cx + gap + plateW + lead * 0.56, cy + FromDIP(2));

        drawRefVal(cy - ph - FromDIP(2), cy + ph + FromDIP(2));
        return;
    }

    // 3. Inductor (4 smooth semicircular coils)
    if (arch == "inductor")
    {
        const double r    = unit * 0.92;
        const double totW = r * 8.0;
        const double lead = unit * 1.6;
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx - totW * 0.5 - lead, cy, cx - totW * 0.5, cy);
        gc->StrokeLine(cx + totW * 0.5, cy, cx + totW * 0.5 + lead, cy);
        drawTerminalDot(cx - totW * 0.5 - lead, cy);
        drawTerminalDot(cx + totW * 0.5 + lead, cy);

        gc->SetPen(wxPen(strokeC, 1.85));
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        constexpr double kPi = 3.14159265358979323846;
        for (int i = 0; i < 4; ++i)
        {
            const double acx = cx - totW * 0.5 + r + i * 2.0 * r;
            wxGraphicsPath arc = gc->CreatePath();
            arc.AddArc(acx, cy, r, kPi, 0.0, true);
            gc->StrokePath(arc);
        }
        drawRefVal(cy - r - FromDIP(4), cy + FromDIP(4));
        return;
    }

    // 4. Ferrite Bead (Compact thin box + diagonal core bar)
    if (arch == "ferrite_bead")
    {
        const double bw   = unit * 3.0;
        const double bh   = unit * 1.35;
        const double lead = unit * 1.8;
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx - bw - lead, cy, cx - bw, cy);
        gc->StrokeLine(cx + bw, cy, cx + bw + lead, cy);
        drawTerminalDot(cx - bw - lead, cy);
        drawTerminalDot(cx + bw + lead, cy);

        gc->SetPen(wxPen(strokeC, 1.8));
        gc->SetBrush(wxBrush(fillC));
        gc->DrawRectangle(cx - bw, cy - bh, bw * 2.0, bh * 2.0);
        gc->StrokeLine(cx - bw * 0.55, cy + bh, cx + bw * 0.55, cy - bh);
        drawRefVal(cy - bh - FromDIP(3), cy + bh + FromDIP(2));
        return;
    }

    // 5. Crystal Resonator
    if (arch == "crystal")
    {
        const double cw   = unit * 0.85;
        const double ch   = unit * 2.1;
        const double px   = unit * 1.55;
        const double lead = unit * 2.4;
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx - px - lead, cy, cx - px, cy);
        gc->StrokeLine(cx + px, cy, cx + px + lead, cy);
        drawTerminalDot(cx - px - lead, cy);
        drawTerminalDot(cx + px + lead, cy);

        gc->SetPen(wxPen(strokeC, 1.9));
        gc->StrokeLine(cx - px, cy - ch * 0.82, cx - px, cy + ch * 0.82);
        gc->StrokeLine(cx + px, cy - ch * 0.82, cx + px, cy + ch * 0.82);
        gc->SetBrush(wxBrush(fillC));
        gc->DrawRectangle(cx - cw, cy - ch, cw * 2.0, ch * 2.0);
        drawRefVal(cy - ch - FromDIP(2), cy + ch + FromDIP(2));
        return;
    }

    // 6. Diodes: Standard / Schottky / TVS / LED (Authentic, compact, never a giant box!)
    if (arch == "diode" || arch == "schottky" || arch == "tvs" || arch == "led")
    {
        const double tw   = unit * 1.65;
        const double th   = unit * 1.75;
        const double lead = unit * 2.6;

        // KiCad polarity: Pin 1 (left) = Cathode K, Pin 2 (right) = Anode A
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx - tw - lead, cy, cx - tw, cy);
        gc->StrokeLine(cx + tw, cy, cx + tw + lead, cy);
        drawTerminalDot(cx - tw - lead, cy);
        drawTerminalDot(cx + tw + lead, cy);

        // Filled diode triangle pointing left (A -> K)
        wxGraphicsPath tri = gc->CreatePath();
        tri.MoveToPoint(cx + tw, cy - th);
        tri.AddLineToPoint(cx + tw, cy + th);
        tri.AddLineToPoint(cx - tw, cy);
        tri.CloseSubpath();
        gc->SetBrush(wxBrush(fillC));
        gc->SetPen(wxPen(strokeC, 1.9));
        gc->FillPath(tri);
        gc->StrokePath(tri);

        // Cathode bar on left
        gc->SetPen(wxPen(strokeC, 2.1));
        gc->StrokeLine(cx - tw, cy - th, cx - tw, cy + th);

        if (arch == "schottky")
        {
            // Authentic S-hooked Schottky cathode wings!
            const double hook = unit * 0.72;
            const double tip  = unit * 0.52;
            gc->StrokeLine(cx - tw, cy - th, cx - tw + hook, cy - th);
            gc->StrokeLine(cx - tw + hook, cy - th, cx - tw + hook, cy - th + tip);
            gc->StrokeLine(cx - tw, cy + th, cx - tw - hook, cy + th);
            gc->StrokeLine(cx - tw - hook, cy + th, cx - tw - hook, cy + th - tip);
        }
        else if (arch == "tvs")
        {
            // Authentic angled TVS/Zener wings
            const double wing = unit * 0.75;
            gc->StrokeLine(cx - tw, cy - th, cx - tw + wing, cy - th - wing * 0.65);
            gc->StrokeLine(cx - tw, cy + th, cx - tw - wing, cy + th + wing * 0.65);
        }
        else if (arch == "led")
        {
            const std::string lv = LowerAscii(m_partValue);
            wxColour rayC = m_dark ? wxColour(251, 113, 133) : wxColour(220, 38, 38);
            if (lv.find("green") != std::string::npos) rayC = m_dark ? wxColour(74, 222, 128) : wxColour(22, 163, 74);
            else if (lv.find("blue") != std::string::npos) rayC = m_dark ? wxColour(96, 165, 250) : wxColour(37, 99, 235);
            gc->SetPen(wxPen(rayC, 1.5));
            for (int r = 0; r < 2; ++r)
            {
                const double ox = cx + unit * (0.2 - r * 1.15);
                const double oy = cy - th - unit * (0.25 + r * 0.25);
                const double ex = ox - unit * 1.25;
                const double ey = oy - unit * 1.25;
                gc->StrokeLine(ox, oy, ex, ey);
                gc->StrokeLine(ex, ey, ex + unit * 0.55, ey + unit * 0.14);
                gc->StrokeLine(ex, ey, ex + unit * 0.14, ey + unit * 0.55);
            }
        }

        // Pin numbers 1(K) & 2(A) cleanly above leads
        wxFont nf = GetFont();
        nf.SetPointSize(7);
        gc->SetFont(nf, numFg);
        gc->DrawText("1 K", cx - tw - lead + FromDIP(2), cy - FromDIP(12));
        gc->DrawText("A 2", cx + tw + FromDIP(3), cy - FromDIP(12));

        drawRefVal(cy - th - (arch == "led" ? unit * 1.9 : FromDIP(4)), cy + th + FromDIP(3));
        return;
    }

    // 7. MOSFET (Clean AD style: NO outer circle + integrated right-side body diode) & BJT (NPN / PNP)
    if (arch == "nmos" || arch == "pmos" || arch == "npn" || arch == "pnp")
    {
        const double R    = unit * 2.75;
        const double ox   = cx - unit * 0.25;
        const double oy   = cy;
        const double lead = unit * 1.65;

        if (arch == "nmos" || arch == "pmos")
        {
            const double gx   = ox - R * 0.42;
            const double chX  = ox - R * 0.12;
            const double dx   = ox + R * 0.72;
            const double bdX  = dx + R * 0.46;

            // Gate pin + vertical gate plate
            gc->SetPen(wxPen(pinC, 1.8));
            gc->StrokeLine(ox - R - lead, oy, gx - R * 0.30, oy);
            drawTerminalDot(ox - R - lead, oy);
            gc->SetPen(wxPen(strokeC, 2.2));
            gc->StrokeLine(gx - R * 0.30, oy, gx, oy);
            gc->StrokeLine(gx, oy - R * 0.65, gx, oy + R * 0.65);

            // Broken 3-segment enhancement channel
            gc->StrokeLine(chX, oy - R * 0.68, chX, oy - R * 0.30);
            gc->StrokeLine(chX, oy - R * 0.18, chX, oy + R * 0.18);
            gc->StrokeLine(chX, oy + R * 0.30, chX, oy + R * 0.68);

            // Drain (top) & Source (bottom)
            gc->StrokeLine(chX, oy - R * 0.48, dx, oy - R * 0.48);
            gc->StrokeLine(dx, oy - R * 0.48, dx, oy - R * 0.85);
            gc->StrokeLine(chX, oy + R * 0.48, dx, oy + R * 0.48);
            gc->StrokeLine(dx, oy + R * 0.48, dx, oy + R * 0.85);
            gc->SetPen(wxPen(pinC, 1.8));
            gc->StrokeLine(dx, oy - R * 0.85, dx, oy - R - lead * 0.65);
            drawTerminalDot(dx, oy - R - lead * 0.65);
            gc->StrokeLine(dx, oy + R * 0.85, dx, oy + R + lead * 0.65);
            drawTerminalDot(dx, oy + R + lead * 0.65);

            // Substrate bar tied to Source + solid arrow
            gc->SetPen(wxPen(strokeC, 1.9));
            gc->StrokeLine(chX, oy, dx, oy);
            gc->StrokeLine(dx, oy, dx, oy + R * 0.48);
            wxGraphicsPath arr = gc->CreatePath();
            const double aw = R * 0.40, ah = R * 0.21;
            if (arch == "nmos")
            {
                arr.MoveToPoint(chX + 1.0, oy);
                arr.AddLineToPoint(chX + aw, oy - ah);
                arr.AddLineToPoint(chX + aw, oy + ah);
            }
            else
            {
                arr.MoveToPoint(chX + aw, oy);
                arr.AddLineToPoint(chX + 1.0, oy - ah);
                arr.AddLineToPoint(chX + 1.0, oy + ah);
            }
            arr.CloseSubpath();
            gc->SetBrush(wxBrush(strokeC));
            gc->FillPath(arr);

            // Right-side intrinsic body diode (AD classic silhouette)
            const double dH = R * 0.24, dW = R * 0.22;
            gc->SetPen(wxPen(strokeC, 1.8));
            gc->StrokeLine(dx, oy - R * 0.72, bdX, oy - R * 0.72);
            gc->StrokeLine(bdX, oy - R * 0.72, bdX, oy - dH);
            gc->StrokeLine(dx, oy + R * 0.72, bdX, oy + R * 0.72);
            gc->StrokeLine(bdX, oy + R * 0.72, bdX, oy + dH);

            wxGraphicsPath dTri = gc->CreatePath();
            if (arch == "nmos")
            {
                gc->StrokeLine(bdX - dW, oy - dH, bdX + dW, oy - dH);
                dTri.MoveToPoint(bdX, oy - dH);
                dTri.AddLineToPoint(bdX - dW, oy + dH);
                dTri.AddLineToPoint(bdX + dW, oy + dH);
            }
            else
            {
                gc->StrokeLine(bdX - dW, oy + dH, bdX + dW, oy + dH);
                dTri.MoveToPoint(bdX, oy + dH);
                dTri.AddLineToPoint(bdX - dW, oy - dH);
                dTri.AddLineToPoint(bdX + dW, oy - dH);
            }
            dTri.CloseSubpath();
            gc->SetBrush(wxBrush(strokeC));
            gc->FillPath(dTri);

            wxFont nf = GetFont();
            nf.SetPointSize(7);
            gc->SetFont(nf, numFg);
            gc->DrawText("1 G", ox - R - lead, oy - FromDIP(12));
            gc->DrawText("3 D", dx + FromDIP(4), oy - R - FromDIP(8));
            gc->DrawText("2 S", dx + FromDIP(4), oy + R - FromDIP(2));
        }
        else
        {
            gc->SetBrush(wxBrush(fillC));
            gc->SetPen(wxPen(strokeC, 1.6));
            gc->DrawEllipse(ox - R, oy - R, R * 2.0, R * 2.0);
            const double bx = ox - R * 0.30;
            const double dx = ox + R * 0.62;
            gc->SetPen(wxPen(pinC, 1.6));
            gc->StrokeLine(ox - R - lead, oy, bx, oy);
            drawTerminalDot(ox - R - lead, oy);
            gc->SetPen(wxPen(strokeC, 2.2));
            gc->StrokeLine(bx, oy - R * 0.58, bx, oy + R * 0.58);

            // Collector (top) & Emitter (bottom)
            gc->SetPen(wxPen(pinC, 1.6));
            gc->StrokeLine(bx, oy - R * 0.22, dx, oy - R * 0.72);
            gc->StrokeLine(dx, oy - R * 0.72, dx, oy - R - lead * 0.72);
            drawTerminalDot(dx, oy - R - lead * 0.72);

            gc->StrokeLine(bx, oy + R * 0.22, dx, oy + R * 0.72);
            gc->StrokeLine(dx, oy + R * 0.72, dx, oy + R + lead * 0.72);
            drawTerminalDot(dx, oy + R + lead * 0.72);

            // Emitter arrow
            const double mx = (bx + dx) * 0.55;
            const double my = oy + R * 0.49;
            wxGraphicsPath arr = gc->CreatePath();
            if (arch == "npn")
            {
                arr.MoveToPoint(dx - 1.5, oy + R * 0.68);
                arr.AddLineToPoint(mx - R * 0.14, my + R * 0.12);
                arr.AddLineToPoint(mx + R * 0.08, my - R * 0.16);
            }
            else
            {
                arr.MoveToPoint(bx + 2.0, oy + R * 0.26);
                arr.AddLineToPoint(mx + R * 0.14, my - R * 0.06);
                arr.AddLineToPoint(mx - R * 0.08, my + R * 0.20);
            }
            arr.CloseSubpath();
            gc->SetBrush(wxBrush(strokeC));
            gc->FillPath(arr);

            wxFont nf = GetFont();
            nf.SetPointSize(7);
            gc->SetFont(nf, numFg);
            gc->DrawText("1 B", ox - R - lead, oy - FromDIP(12));
            gc->DrawText("3 C", dx + FromDIP(4), oy - R - FromDIP(8));
            gc->DrawText("2 E", dx + FromDIP(4), oy + R - FromDIP(2));
        }

        wxFont rf = GetFont();
        rf.SetPointSize(7);
        rf.SetWeight(wxFONTWEIGHT_BOLD);
        gc->SetFont(rf, refFg);
        gc->DrawText(wxString::FromUTF8("Q? · " + (!m_partValue.empty() ? m_partValue : m_spec.default_value)),
                     FromDIP(8), sz.y - FromDIP(17));
        return;
    }

    // 8. Push Switch & Test Point
    if (arch == "sw_push")
    {
        const double s = unit * 2.2;
        const double lead = unit * 2.0;
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx - s - lead, cy, cx - s, cy);
        gc->StrokeLine(cx + s, cy, cx + s + lead, cy);
        drawTerminalDot(cx - s - lead, cy);
        drawTerminalDot(cx + s + lead, cy);
        gc->SetPen(wxPen(strokeC, 1.8));
        gc->SetBrush(wxBrush(bg));
        gc->DrawEllipse(cx - s - 3.0, cy - 3.0, 6.0, 6.0);
        gc->DrawEllipse(cx + s - 3.0, cy - 3.0, 6.0, 6.0);
        gc->StrokeLine(cx - s - 2.0, cy - unit * 1.4, cx + s + 2.0, cy - unit * 1.4);
        gc->StrokeLine(cx, cy - unit * 1.4, cx, cy - unit * 2.6);
        drawRefVal(cy - unit * 2.8, cy + FromDIP(5));
        return;
    }
    if (arch == "test_point")
    {
        const double r = unit * 1.45;
        gc->SetPen(wxPen(strokeC, 2.0));
        gc->SetBrush(wxBrush(fillC));
        gc->DrawEllipse(cx - r, cy - r - unit, r * 2.0, r * 2.0);
        gc->SetPen(wxPen(pinC, 1.6));
        gc->StrokeLine(cx, cy + r - unit, cx, cy + unit * 2.6);
        drawTerminalDot(cx, cy + unit * 2.6);
        drawRefVal(cy - r - unit - FromDIP(2), cy + unit * 2.8);
        return;
    }

    // 9. Compact, Proportionally-Sized IC & Connector (Multi-Unit & Large ICs strictly 2-sided LEFT+RIGHT!)
    std::vector<const agent::SynthPinSpec*> lPins, rPins, tPins, bPins;
    for (const auto& p : m_spec.pins)
    {
        if (std::max(1, p.unit) != m_activeUnit) continue;
        if (p.side == "right") rPins.push_back(&p);
        else if (p.side == "top") tPins.push_back(&p);
        else if (p.side == "bottom") bPins.push_back(&p);
        else lPins.push_back(&p);
    }
    if (m_maxUnits > 1 || tPins.size() > 2 || bPins.size() > 2)
    {
        std::vector<const agent::SynthPinSpec*> mergedL;
        mergedL.reserve(tPins.size() + lPins.size() + bPins.size());
        mergedL.insert(mergedL.end(), tPins.begin(), tPins.end());
        mergedL.insert(mergedL.end(), lPins.begin(), lPins.end());
        mergedL.insert(mergedL.end(), bPins.begin(), bPins.end());
        lPins = std::move(mergedL);
        tPins.clear();
        bPins.clear();
    }

    const size_t maxL = std::min<size_t>(lPins.size(), 7);
    const size_t maxR = std::min<size_t>(rPins.size(), 7);
    const size_t maxT = std::min<size_t>(tPins.size(), 4);
    const size_t maxB = std::min<size_t>(bPins.size(), 4);
    const size_t sideRows = (std::max)({maxL, maxR, static_cast<size_t>(1)});
    const size_t tbCols   = (std::max)({maxT, maxB, static_cast<size_t>(0)});

    wxFont pinF = GetFont();
    pinF.SetPointSize(m_compact ? 6 : 7);
    wxFont numF = GetFont();
    numF.SetPointSize(6);

    double maxLText = 0.0, maxRText = 0.0;
    gc->SetFont(pinF, txtFg);
    for (size_t i = 0; i < maxL; ++i)
    {
        double w = 0, h = 0, d = 0, e = 0;
        gc->GetTextExtent(wxString::FromUTF8(lPins[i]->name), &w, &h, &d, &e);
        maxLText = (std::max)(maxLText, w);
    }
    for (size_t i = 0; i < maxR; ++i)
    {
        double w = 0, h = 0, d = 0, e = 0;
        gc->GetTextExtent(wxString::FromUTF8(rPins[i]->name), &w, &h, &d, &e);
        maxRText = (std::max)(maxRText, w);
    }

    const double pinLen = FromDIP(m_compact ? 12 : 16);
    const double tbLen  = FromDIP(m_compact ? 10 : 13);
    const double minW   = FromDIP(m_compact ? 56 : 70);
    const double maxW   = static_cast<double>(sz.x) - pinLen * 2.0 - FromDIP(24);
    const double wantW  = (std::max)({minW, maxLText + maxRText + FromDIP(18),
                                      static_cast<double>(tbCols) * FromDIP(28) + FromDIP(14)});
    const double bw     = std::clamp(wantW, minW, (std::max)(minW, maxW));

    const double rowStep = FromDIP(m_compact ? 12 : 14);
    const double tbPad   = (!tPins.empty() ? FromDIP(14) : FromDIP(5)) +
                           (!bPins.empty() ? FromDIP(14) : FromDIP(5));
    const double minH    = FromDIP(m_compact ? 38 : 44);
    const double maxH    = static_cast<double>(sz.y) - tbLen * 2.0 - FromDIP(34);
    const double wantH   = static_cast<double>(sideRows) * rowStep + tbPad;
    const double bh      = std::clamp(wantH, minH, (std::max)(minH, maxH));

    const double bx = (sz.x - bw) * 0.5;
    const double by = (sz.y - bh) * 0.5 + FromDIP(3);

    // Compact rounded-corner IC body with crisp border
    gc->SetBrush(wxBrush(fillC));
    gc->SetPen(wxPen(strokeC, 1.65));
    gc->DrawRoundedRectangle(bx, by, bw, bh, FromDIP(2));

    // Connector inner stripe accent
    if (arch == "connector")
    {
        gc->SetPen(wxPen(strokeC, 0.9));
        if (!lPins.empty()) gc->StrokeLine(bx + FromDIP(5), by, bx + FromDIP(5), by + bh);
        if (!rPins.empty()) gc->StrokeLine(bx + bw - FromDIP(5), by, bx + bw - FromDIP(5), by + bh);
    }

    // Subtle Ref + Value neatly placed in top bar left of Reset/Zoom buttons (never overlaps 重置!)
    {
        const double leftBound  = FromDIP(46);
        const double rightBound = static_cast<double>(sz.x) - FromDIP(std::abs(m_zoom - 1.0) > 0.02 ? 78 : 42);
        const double availW     = rightBound - leftBound;
        if (availW >= FromDIP(30))
        {
            wxFont rf = GetFont();
            rf.SetPointSize(7);
            rf.SetWeight(wxFONTWEIGHT_BOLD);
            gc->SetFont(rf, refFg);
            const std::string symLabel = (m_spec.reference_prefix.empty() ? "U" : m_spec.reference_prefix) + "? · " +
                                         (!m_partValue.empty() ? m_partValue : m_spec.default_value);
            double tw = 0, th = 0, td = 0, te = 0;
            const wxString ws = wxString::FromUTF8(symLabel);
            gc->GetTextExtent(ws, &tw, &th, &td, &te);
            gc->PushState();
            gc->Clip(leftBound, FromDIP(4), availW, FromDIP(18));
            const double drawX = (tw <= availW) ? (rightBound - tw) : leftBound;
            gc->DrawText(ws, drawX, FromDIP(6));
            gc->PopState();
        }
    }

    // Draw Left pins (lead + pin number + pin name)
    const double lTop = by + (!tPins.empty() ? FromDIP(12) : FromDIP(4));
    const double lBot = by + bh - (!bPins.empty() ? FromDIP(12) : FromDIP(4));
    for (size_t i = 0; i < maxL; ++i)
    {
        const double py = lTop + (lBot - lTop) * (static_cast<double>(i) + 0.5) / static_cast<double>(maxL);
        gc->SetPen(wxPen(pinC, 1.4));
        gc->StrokeLine(bx - pinLen, py, bx, py);
        drawTerminalDot(bx - pinLen, py);

        gc->SetFont(numF, numFg);
        double nw = 0, nh = 0, nd = 0, ne = 0;
        const wxString nStr = wxString::FromUTF8(lPins[i]->number);
        gc->GetTextExtent(nStr, &nw, &nh, &nd, &ne);
        gc->DrawText(nStr, bx - nw - FromDIP(3), py - nh - 1.0);

        gc->SetFont(pinF, txtFg);
        double tw = 0, th = 0, td = 0, te = 0;
        const wxString nm = wxString::FromUTF8(lPins[i]->name);
        gc->GetTextExtent(nm, &tw, &th, &td, &te);
        gc->DrawText(nm, bx + FromDIP(4), py - th * 0.5);
    }

    // Draw Right pins (lead + pin number + pin name)
    for (size_t i = 0; i < maxR; ++i)
    {
        const double py = lTop + (lBot - lTop) * (static_cast<double>(i) + 0.5) / static_cast<double>(maxR);
        gc->SetPen(wxPen(pinC, 1.4));
        gc->StrokeLine(bx + bw, py, bx + bw + pinLen, py);
        drawTerminalDot(bx + bw + pinLen, py);

        gc->SetFont(numF, numFg);
        double nw = 0, nh = 0, nd = 0, ne = 0;
        const wxString nStr = wxString::FromUTF8(rPins[i]->number);
        gc->GetTextExtent(nStr, &nw, &nh, &nd, &ne);
        gc->DrawText(nStr, bx + bw + FromDIP(3), py - nh - 1.0);

        gc->SetFont(pinF, txtFg);
        double tw = 0, th = 0, td = 0, te = 0;
        const wxString nm = wxString::FromUTF8(rPins[i]->name);
        gc->GetTextExtent(nm, &tw, &th, &td, &te);
        gc->DrawText(nm, bx + bw - tw - FromDIP(4), py - th * 0.5);
    }

    // Draw Top power pins WITH crisp pin names + pin numbers!
    for (size_t i = 0; i < maxT; ++i)
    {
        const double px = bx + bw * (static_cast<double>(i) + 0.5) / static_cast<double>(maxT);
        gc->SetPen(wxPen(m_dark ? wxColour(244, 108, 102) : wxColour(200, 44, 40), 1.4));
        gc->StrokeLine(px, by - tbLen, px, by);
        drawTerminalDot(px, by - tbLen);

        gc->SetFont(numF, numFg);
        gc->DrawText(wxString::FromUTF8(tPins[i]->number), px + FromDIP(3), by - tbLen + FromDIP(1));

        gc->SetFont(pinF, txtFg);
        double tw = 0, th = 0, td = 0, te = 0;
        const wxString nm = wxString::FromUTF8(tPins[i]->name);
        gc->GetTextExtent(nm, &tw, &th, &td, &te);
        gc->DrawText(nm, px - tw * 0.5, by + FromDIP(2));
    }

    // Draw Bottom ground pins WITH crisp pin names (e.g. GND!) + pin numbers!
    for (size_t i = 0; i < maxB; ++i)
    {
        const double px = bx + bw * (static_cast<double>(i) + 0.5) / static_cast<double>(maxB);
        gc->SetPen(wxPen(m_dark ? wxColour(146, 160, 180) : wxColour(86, 102, 122), 1.4));
        gc->StrokeLine(px, by + bh, px, by + bh + tbLen);
        drawTerminalDot(px, by + bh + tbLen);

        gc->SetFont(numF, numFg);
        gc->DrawText(wxString::FromUTF8(bPins[i]->number), px + FromDIP(3), by + bh + FromDIP(1));

        gc->SetFont(pinF, txtFg);
        double tw = 0, th = 0, td = 0, te = 0;
        const wxString nm = wxString::FromUTF8(bPins[i]->name);
        gc->GetTextExtent(nm, &tw, &th, &td, &te);
        gc->DrawText(nm, px - tw * 0.5, by + bh - th - FromDIP(2));
    }

    if (lPins.size() > maxL || rPins.size() > maxR)
    {
        gc->SetFont(numF, numFg);
        const std::string more = "共 " + std::to_string(m_spec.pins.size()) + " 引脚";
        gc->DrawText(wxString::FromUTF8(more), FromDIP(8), sz.y - FromDIP(15));
    }
}

}  // namespace lixteen::wb
