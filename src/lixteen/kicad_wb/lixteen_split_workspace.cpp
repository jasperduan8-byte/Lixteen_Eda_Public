#include "kicad_wb/lixteen_split_workspace.h"
#include "kicad_wb/lixteen_macos_embed.h"

#include <class_draw_panel_gal.h>
#include <eda_draw_frame.h>
#include <gal/graphics_abstraction_layer.h>
#include <kiway_player.h>
#include <pgm_base.h>
#include <settings/common_settings.h>

#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/utils.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <deque>
#include <fstream>
#include <limits>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace lixteen::wb
{

namespace
{

constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

std::string UpperAscii(std::string aStr)
{
    for (char& ch : aStr)
    {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return aStr;
}

struct SchSExprNode
{
    std::string               atom;
    bool                      quoted = false;
    std::vector<SchSExprNode> children;

    bool IsList() const { return !children.empty(); }
    const std::string& Head() const
    {
        static const std::string kEmpty;
        return children.empty() ? kEmpty : children[0].atom;
    }
};

struct SchPoint
{
    double x = 0.0;
    double y = 0.0;
};

struct SchWireSeg
{
    double x1 = 0.0;
    double y1 = 0.0;
    double x2 = 0.0;
    double y2 = 0.0;
    bool   isBus = false;
};

struct SchLabelItem
{
    enum class Kind
    {
        Local = 0,
        Global,
        Hierarchical
    };
    Kind        kind = Kind::Local;
    std::string text;
    double      x = 0.0;
    double      y = 0.0;
    double      angle = 0.0;
};

struct SchSymRect
{
    double x1 = 0.0;
    double y1 = 0.0;
    double x2 = 0.0;
    double y2 = 0.0;
};

struct SchSymPoly
{
    std::vector<SchPoint> pts;
};

struct SchSymCircle
{
    double cx = 0.0;
    double cy = 0.0;
    double r = 0.0;
};

struct SchSymPin
{
    double x = 0.0;
    double y = 0.0;
    double angle = 0.0;
    double length = 2.54;
};

struct SchLibShapeDef
{
    std::vector<SchSymRect>   rects;
    std::vector<SchSymPoly>   polys;
    std::vector<SchSymCircle> circles;
    std::vector<SchSymPin>    pins;
};

struct SchPlacedSymbol
{
    std::string libId;
    std::string refDes;
    std::string value;
    double      x = 0.0;
    double      y = 0.0;
    double      angle = 0.0;
    bool        mirrorX = false;
    bool        mirrorY = false;
    double      refX = 0.0;
    double      refY = 0.0;
    bool        hasRefPos = false;
    double      valX = 0.0;
    double      valY = 0.0;
    bool        hasValPos = false;
};

struct SchSheetBox
{
    double      x = 0.0;
    double      y = 0.0;
    double      w = 20.0;
    double      h = 15.0;
    std::string sheetName;
    std::string sheetFile;
};

struct SchTextNote
{
    std::string text;
    double      x = 0.0;
    double      y = 0.0;
};

struct SchToken
{
    enum class Type
    {
        LParen,
        RParen,
        Atom,
        String
    };
    Type        type = Type::Atom;
    std::string text;
};

std::vector<SchToken> TokenizeSExpr(const std::string& aSrc)
{
    std::vector<SchToken> out;
    out.reserve(aSrc.size() / 6);
    const size_t n = aSrc.size();
    size_t       i = 0;

    while (i < n)
    {
        const unsigned char c = static_cast<unsigned char>(aSrc[i]);
        if (std::isspace(c))
        {
            ++i;
            continue;
        }
        if (c == '(')
        {
            out.push_back({SchToken::Type::LParen, {}});
            ++i;
            continue;
        }
        if (c == ')')
        {
            out.push_back({SchToken::Type::RParen, {}});
            ++i;
            continue;
        }
        if (c == '"')
        {
            ++i;
            std::string val;
            while (i < n)
            {
                const char sc = aSrc[i];
                if (sc == '\\' && i + 1 < n)
                {
                    const char esc = aSrc[i + 1];
                    if (esc == 'n')
                        val.push_back('\n');
                    else if (esc == 'r')
                        val.push_back('\r');
                    else if (esc == 't')
                        val.push_back('\t');
                    else
                        val.push_back(esc);
                    i += 2;
                    continue;
                }
                if (sc == '"')
                {
                    ++i;
                    break;
                }
                val.push_back(sc);
                ++i;
            }
            out.push_back({SchToken::Type::String, std::move(val)});
            continue;
        }

        const size_t start = i;
        while (i < n)
        {
            const unsigned char ch = static_cast<unsigned char>(aSrc[i]);
            if (std::isspace(ch) || ch == '(' || ch == ')' || ch == '"')
            {
                break;
            }
            ++i;
        }
        out.push_back({SchToken::Type::Atom, aSrc.substr(start, i - start)});
    }
    return out;
}

SchSExprNode ParseSExprList(const std::vector<SchToken>& aTokens, size_t& aPos, int aDepth)
{
    SchSExprNode node;
    if (aPos >= aTokens.size() || aTokens[aPos].type != SchToken::Type::LParen || aDepth > 96)
    {
        return node;
    }
    ++aPos;  // skip '('
    while (aPos < aTokens.size())
    {
        const SchToken& tok = aTokens[aPos];
        if (tok.type == SchToken::Type::RParen)
        {
            ++aPos;
            break;
        }
        if (tok.type == SchToken::Type::LParen)
        {
            // Skip bulk embedded binary blobs that aren't needed for sheet geometry
            if (aPos + 1 < aTokens.size() &&
                (aTokens[aPos + 1].text == "embedded_fonts" || aTokens[aPos + 1].text == "data"))
            {
                int nested = 1;
                ++aPos;
                while (aPos < aTokens.size() && nested > 0)
                {
                    if (aTokens[aPos].type == SchToken::Type::LParen)
                        ++nested;
                    else if (aTokens[aPos].type == SchToken::Type::RParen)
                        --nested;
                    ++aPos;
                }
                continue;
            }
            node.children.push_back(ParseSExprList(aTokens, aPos, aDepth + 1));
        }
        else
        {
            SchSExprNode leaf;
            leaf.atom   = tok.text;
            leaf.quoted = (tok.type == SchToken::Type::String);
            node.children.push_back(std::move(leaf));
            ++aPos;
        }
    }
    return node;
}

const SchSExprNode* FindChild(const SchSExprNode& aNode, const char* aKey)
{
    for (const auto& ch : aNode.children)
    {
        if (!ch.children.empty() && ch.Head() == aKey)
        {
            return &ch;
        }
    }
    return nullptr;
}

bool ParseDoubleAtom(const SchSExprNode& aNode, size_t aIdx, double& aOut)
{
    if (aIdx >= aNode.children.size())
    {
        return false;
    }
    try
    {
        size_t consumed = 0;
        aOut            = std::stod(aNode.children[aIdx].atom, &consumed);
        return consumed > 0;
    }
    catch (...)
    {
        return false;
    }
}

void ParseAtNode(const SchSExprNode& aParent, double& aX, double& aY, double* aAngle = nullptr)
{
    if (const SchSExprNode* at = FindChild(aParent, "at"))
    {
        ParseDoubleAtom(*at, 1, aX);
        ParseDoubleAtom(*at, 2, aY);
        if (aAngle)
        {
            double ang = 0.0;
            if (ParseDoubleAtom(*at, 3, ang))
            {
                *aAngle = ang;
            }
        }
    }
}

void CollectLibSymbolGeometry(const SchSExprNode& aNode, SchLibShapeDef& aDef)
{
    for (const auto& ch : aNode.children)
    {
        if (ch.children.empty())
        {
            continue;
        }
        const std::string& h = ch.Head();
        if (h == "rectangle")
        {
            SchSymRect r;
            if (const SchSExprNode* s = FindChild(ch, "start"))
            {
                ParseDoubleAtom(*s, 1, r.x1);
                ParseDoubleAtom(*s, 2, r.y1);
            }
            if (const SchSExprNode* e = FindChild(ch, "end"))
            {
                ParseDoubleAtom(*e, 1, r.x2);
                ParseDoubleAtom(*e, 2, r.y2);
            }
            aDef.rects.push_back(r);
        }
        else if (h == "polyline")
        {
            if (const SchSExprNode* pts = FindChild(ch, "pts"))
            {
                SchSymPoly poly;
                for (const auto& p : pts->children)
                {
                    if (!p.children.empty() && p.Head() == "xy")
                    {
                        SchPoint pt;
                        if (ParseDoubleAtom(p, 1, pt.x) && ParseDoubleAtom(p, 2, pt.y))
                        {
                            poly.pts.push_back(pt);
                        }
                    }
                }
                if (poly.pts.size() >= 2)
                {
                    aDef.polys.push_back(std::move(poly));
                }
            }
        }
        else if (h == "circle")
        {
            SchSymCircle c;
            if (const SchSExprNode* ctr = FindChild(ch, "center"))
            {
                ParseDoubleAtom(*ctr, 1, c.cx);
                ParseDoubleAtom(*ctr, 2, c.cy);
            }
            if (const SchSExprNode* rad = FindChild(ch, "radius"))
            {
                ParseDoubleAtom(*rad, 1, c.r);
            }
            if (c.r > 0.01)
            {
                aDef.circles.push_back(c);
            }
        }
        else if (h == "pin")
        {
            SchSymPin pin;
            ParseAtNode(ch, pin.x, pin.y, &pin.angle);
            if (const SchSExprNode* len = FindChild(ch, "length"))
            {
                ParseDoubleAtom(*len, 1, pin.length);
            }
            aDef.pins.push_back(pin);
        }
        else if (h == "symbol")
        {
            CollectLibSymbolGeometry(ch, aDef);
        }
    }
}

SchPoint TransformLibPtToSheet(const SchPlacedSymbol& aSym, double aLx, double aLy)
{
    double x = aSym.mirrorY ? -aLx : aLx;
    double y = aSym.mirrorX ? -aLy : aLy;
    const double rad = aSym.angle * kDegToRad;
    const double cs  = std::cos(rad);
    const double sn  = std::sin(rad);
    const double rx  = x * cs - y * sn;
    const double ry  = x * sn + y * cs;
    return {aSym.x + rx, aSym.y - ry};
}

double PointToSegmentDistSq(double px, double py, const SchWireSeg& s)
{
    const double vx = s.x2 - s.x1;
    const double vy = s.y2 - s.y1;
    const double wx = px - s.x1;
    const double wy = py - s.y1;
    const double lenSq = vx * vx + vy * vy;
    if (lenSq <= 1e-9)
    {
        return wx * wx + wy * wy;
    }
    const double t  = std::clamp((wx * vx + wy * vy) / lenSq, 0.0, 1.0);
    const double dx = (s.x1 + t * vx) - px;
    const double dy = (s.y1 + t * vy) - py;
    return dx * dx + dy * dy;
}

bool SegmentsConnect(const SchWireSeg& aA, const SchWireSeg& aB)
{
    constexpr double kTolSq = 0.08 * 0.08;
    return PointToSegmentDistSq(aA.x1, aA.y1, aB) <= kTolSq ||
           PointToSegmentDistSq(aA.x2, aA.y2, aB) <= kTolSq ||
           PointToSegmentDistSq(aB.x1, aB.y1, aA) <= kTolSq ||
           PointToSegmentDistSq(aB.x2, aB.y2, aA) <= kTolSq;
}

}  // namespace

struct LIXTEEN_SCH_COMPARE_PANE::ParsedSheetData
{
    std::unordered_map<std::string, SchLibShapeDef> libSymbols;
    std::vector<SchWireSeg>                         wires;
    std::vector<SchPoint>                           junctions;
    std::vector<SchPoint>                           noConnects;
    std::vector<SchLabelItem>                       labels;
    std::vector<SchPlacedSymbol>                    symbols;
    std::vector<SchSheetBox>                        sheets;
    std::vector<SchTextNote>                        texts;
    std::vector<SchSymPoly>                         freePolys;

    double minX = 0.0;
    double minY = 0.0;
    double maxX = 297.0;
    double maxY = 210.0;
    bool   valid = false;
};

class LIXTEEN_SCH_COMPARE_PANE::CanvasPanel final : public wxPanel
{
public:
    CanvasPanel(wxWindow* aParent, LIXTEEN_SCH_COMPARE_PANE* aOwner) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxWANTS_CHARS),
            m_owner(aOwner),
            m_data(std::make_shared<ParsedSheetData>())
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);

        Bind(wxEVT_PAINT, &CanvasPanel::onPaint, this);
        Bind(wxEVT_SIZE, &CanvasPanel::onSize, this);
        Bind(wxEVT_MOUSEWHEEL, &CanvasPanel::onWheel, this);
        Bind(wxEVT_RIGHT_DOWN, &CanvasPanel::onPanDown, this);
        Bind(wxEVT_MIDDLE_DOWN, &CanvasPanel::onPanDown, this);
        Bind(wxEVT_RIGHT_UP, &CanvasPanel::onPanUp, this);
        Bind(wxEVT_MIDDLE_UP, &CanvasPanel::onPanUp, this);
        Bind(wxEVT_MOTION, &CanvasPanel::onMotion, this);
        Bind(wxEVT_MOUSE_CAPTURE_LOST, &CanvasPanel::onCaptureLost, this);
        Bind(wxEVT_LEFT_UP, &CanvasPanel::onLeftUp, this);
    }

    void SetSheetData(std::shared_ptr<ParsedSheetData> aData)
    {
        m_data = aData ? std::move(aData) : std::make_shared<ParsedSheetData>();
        recomputeHighlight();
        ZoomFit();
    }

    bool   HasValidData() const { return m_data && m_data->valid; }
    size_t SymbolCount() const { return m_data ? m_data->symbols.size() : 0; }

    void SetHighlightedNet(const std::string& aNet)
    {
        if (m_hlNet != aNet)
        {
            m_hlNet = aNet;
            recomputeHighlight();
            Refresh();
        }
    }

    void SetHighlightedRef(const std::string& aRef)
    {
        if (m_hlRef != aRef)
        {
            m_hlRef = aRef;
            Refresh();
        }
    }

    void ZoomFit()
    {
        const wxSize sz = GetClientSize();
        if (!m_data || !m_data->valid || sz.x < 40 || sz.y < 40)
        {
            m_hasFit = false;
            Refresh();
            return;
        }
        const double worldW = std::max(20.0, m_data->maxX - m_data->minX);
        const double worldH = std::max(20.0, m_data->maxY - m_data->minY);
        const double margin = 24.0;
        const double sx     = std::max(10.0, static_cast<double>(sz.x) - 2.0 * margin) / worldW;
        const double sy     = std::max(10.0, static_cast<double>(sz.y) - 2.0 * margin) / worldH;
        m_zoom              = std::clamp(std::min(sx, sy), 0.35, 36.0);
        m_panWorldX         = (m_data->minX + m_data->maxX) * 0.5;
        m_panWorldY         = (m_data->minY + m_data->maxY) * 0.5;
        m_hasFit            = true;
        Refresh();
    }

private:
    wxPoint2DDouble worldToScreen(double aWx, double aWy, const wxSize& aSz) const
    {
        return {(aWx - m_panWorldX) * m_zoom + static_cast<double>(aSz.x) * 0.5,
                (aWy - m_panWorldY) * m_zoom + static_cast<double>(aSz.y) * 0.5};
    }

    wxPoint2DDouble screenToWorld(const wxPoint& aPt, const wxSize& aSz) const
    {
        return {(static_cast<double>(aPt.x) - static_cast<double>(aSz.x) * 0.5) / m_zoom + m_panWorldX,
                (static_cast<double>(aPt.y) - static_cast<double>(aSz.y) * 0.5) / m_zoom + m_panWorldY};
    }

    void recomputeHighlight()
    {
        m_hlWireIndices.clear();
        m_hlLabelIndices.clear();
        if (!m_data || m_hlNet.empty())
        {
            return;
        }
        const std::string target = UpperAscii(m_hlNet);
        std::deque<size_t> q;
        std::unordered_set<size_t> visitedWires;

        for (size_t i = 0; i < m_data->labels.size(); ++i)
        {
            const auto& lbl = m_data->labels[i];
            if (UpperAscii(lbl.text) == target)
            {
                m_hlLabelIndices.insert(i);
                for (size_t wi = 0; wi < m_data->wires.size(); ++wi)
                {
                    if (!visitedWires.contains(wi) &&
                        PointToSegmentDistSq(lbl.x, lbl.y, m_data->wires[wi]) <= 0.16)
                    {
                        visitedWires.insert(wi);
                        q.push_back(wi);
                    }
                }
            }
        }

        while (!q.empty())
        {
            const size_t wi = q.front();
            q.pop_front();
            m_hlWireIndices.insert(wi);
            const auto& w = m_data->wires[wi];
            for (size_t nj = 0; nj < m_data->wires.size(); ++nj)
            {
                if (!visitedWires.contains(nj) && SegmentsConnect(w, m_data->wires[nj]))
                {
                    visitedWires.insert(nj);
                    q.push_back(nj);
                }
            }
        }
    }

    void onSize(wxSizeEvent& aEvt)
    {
        if (!m_hasFit)
        {
            ZoomFit();
        }
        else
        {
            Refresh();
        }
        aEvt.Skip();
    }

    void onWheel(wxMouseEvent& aEvt)
    {
        const int rot = aEvt.GetWheelRotation();
        if (rot == 0)
        {
            return;
        }
        const wxSize sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }

        int  modZoom   = WXK_CONTROL;
        int  modPanH   = WXK_SHIFT;
        bool horizPan  = true;
        bool revZoom   = false;
        bool revPanH   = false;
        if (COMMON_SETTINGS* cfg = Pgm().GetCommonSettings())
        {
            modZoom  = cfg->m_Input.scroll_modifier_zoom;
            modPanH  = cfg->m_Input.scroll_modifier_pan_h;
            horizPan = cfg->m_Input.horizontal_pan;
            revZoom  = cfg->m_Input.reverse_scroll_zoom;
            revPanH  = cfg->m_Input.reverse_scroll_pan_h;
        }

        const double wheelPanSpeed = 0.001;
        const int    axis          = aEvt.GetWheelAxis();

        // Native horizontal scroll wheel / touchpad horizontal gesture
        if (axis == wxMOUSE_WHEEL_HORIZONTAL)
        {
            if (!horizPan)
            {
                return;
            }
            const double worldW = static_cast<double>(sz.x) / std::max(0.1, m_zoom);
            m_panWorldX += worldW * (static_cast<double>(rot) * wheelPanSpeed);
            m_hasFit = true;
            Refresh();
            return;
        }

        int modifiers = 0;
        if (aEvt.ShiftDown())
            modifiers = WXK_SHIFT;
        else if (aEvt.ControlDown())
            modifiers = WXK_CONTROL;
        else if (aEvt.AltDown())
            modifiers = WXK_ALT;

        if (modifiers == modZoom)
        {
            const int             effRot = rot * (revZoom ? -1 : 1);
            const wxPoint2DDouble before = screenToWorld(aEvt.GetPosition(), sz);
            const double          factor = (effRot > 0) ? 1.18 : (1.0 / 1.18);
            m_zoom                       = std::clamp(m_zoom * factor, 0.25, 48.0);
            const wxPoint2DDouble after  = screenToWorld(aEvt.GetPosition(), sz);
            m_panWorldX += (before.m_x - after.m_x);
            m_panWorldY += (before.m_y - after.m_y);
        }
        else if (modifiers == modPanH)
        {
            const double worldW = static_cast<double>(sz.x) / std::max(0.1, m_zoom);
            const double dx     = worldW * (static_cast<double>(rot) * wheelPanSpeed);
            m_panWorldX += (revPanH ? dx : -dx);
        }
        else
        {
            const double worldH = static_cast<double>(sz.y) / std::max(0.1, m_zoom);
            const double dy     = worldH * (static_cast<double>(rot) * wheelPanSpeed);
            m_panWorldY -= dy;
        }
        m_hasFit = true;
        Refresh();
    }

    void onPanDown(wxMouseEvent& aEvt)
    {
        m_panning      = true;
        m_panStartPt   = aEvt.GetPosition();
        m_panStartW    = {m_panWorldX, m_panWorldY};
        if (!HasCapture())
        {
            CaptureMouse();
        }
        SetCursor(wxCursor(wxCURSOR_SIZING));
    }

    void onPanUp(wxMouseEvent&)
    {
        m_panning = false;
        if (HasCapture())
        {
            ReleaseMouse();
        }
        SetCursor(wxNullCursor);
    }

    void onCaptureLost(wxMouseCaptureLostEvent&)
    {
        m_panning = false;
        SetCursor(wxNullCursor);
    }

    void onMotion(wxMouseEvent& aEvt)
    {
        if (m_panning)
        {
            const wxPoint d = aEvt.GetPosition() - m_panStartPt;
            m_panWorldX     = m_panStartW.m_x - static_cast<double>(d.x) / std::max(0.1, m_zoom);
            m_panWorldY     = m_panStartW.m_y - static_cast<double>(d.y) / std::max(0.1, m_zoom);
            m_hasFit        = true;
            Refresh();
        }
    }

    void onLeftUp(wxMouseEvent& aEvt)
    {
        if (!m_data || m_data->labels.empty())
        {
            return;
        }
        const wxSize          sz  = GetClientSize();
        const wxPoint2DDouble wpt = screenToWorld(aEvt.GetPosition(), sz);
        const double          tol = std::max(2.5, 16.0 / std::max(0.5, m_zoom));

        double      bestDist = tol * tol;
        std::string hitNet;
        for (const auto& lbl : m_data->labels)
        {
            const double dx = lbl.x - wpt.m_x;
            const double dy = lbl.y - wpt.m_y;
            const double d2 = dx * dx + dy * dy;
            if (d2 < bestDist)
            {
                bestDist = d2;
                hitNet   = lbl.text;
            }
        }
        if (!hitNet.empty())
        {
            SetHighlightedNet(hitNet);
            if (m_owner && m_owner->m_onNetClicked)
            {
                m_owner->m_onNetClicked(hitNet);
            }
        }
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }

        const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
        const MacThemePalette    pal  = GetMacPalette(mode);

        wxColour bgCol;
        wxColour gridCol;
        wxColour wireCol;
        wxColour busCol;
        wxColour symFillCol;
        wxColour symStrokeCol;
        wxColour pinCol;
        wxColour labelCol;
        wxColour textCol;
        wxColour refHlCol;
        wxColour netGlowCol;

        if (mode == LIXTEEN_THEME_MODE::DARK)
        {
            bgCol        = wxColour(21, 24, 32);
            gridCol      = wxColour(38, 42, 54);
            wireCol      = wxColour(92, 158, 245);
            busCol       = wxColour(56, 189, 248);
            symFillCol   = wxColour(21, 24, 32, 0);
            symStrokeCol = wxColour(212, 96, 96);
            pinCol       = wxColour(226, 232, 240);
            labelCol     = wxColour(224, 118, 118);
            textCol      = wxColour(241, 245, 249);
            refHlCol     = wxColour(125, 211, 252);
            netGlowCol   = wxColour(56, 189, 248);
        }
        else if (mode == LIXTEEN_THEME_MODE::EYECARE)
        {
            bgCol        = wxColour(232, 239, 234);  // Warm stone-sage paper
            gridCol      = wxColour(203, 216, 207);
            wireCol      = wxColour(0, 0, 128);
            busCol       = wxColour(0, 48, 160);
            symFillCol   = wxColour(232, 239, 234, 0);
            symStrokeCol = wxColour(128, 0, 0);
            pinCol       = wxColour(0, 0, 0);
            labelCol     = wxColour(128, 0, 0);
            textCol      = wxColour(20, 36, 62);
            refHlCol     = wxColour(0, 82, 204);
            netGlowCol   = wxColour(15, 118, 110);
        }
        else
        {
            bgCol        = wxColour(252, 252, 253);
            gridCol      = wxColour(228, 232, 239);
            wireCol      = wxColour(0, 0, 128);
            busCol       = wxColour(0, 48, 168);
            symFillCol   = wxColour(255, 255, 255, 0);
            symStrokeCol = wxColour(128, 0, 0);
            pinCol       = wxColour(0, 0, 0);
            labelCol     = wxColour(128, 0, 0);
            textCol      = wxColour(18, 32, 68);
            refHlCol     = wxColour(0, 82, 204);
            netGlowCol   = wxColour(0, 122, 255);
        }

        dc.SetBackground(wxBrush(bgCol));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // Subtle alignment grid dots
        const double stepMm = (m_zoom * 5.0 >= 12.0) ? 5.0 : 20.0;
        const wxPoint2DDouble tl = screenToWorld({0, 0}, sz);
        const wxPoint2DDouble br = screenToWorld({sz.x, sz.y}, sz);
        const double startGx = std::floor(tl.m_x / stepMm) * stepMm;
        const double startGy = std::floor(tl.m_y / stepMm) * stepMm;
        if ((br.m_x - tl.m_x) / stepMm < 95.0 && (br.m_y - tl.m_y) / stepMm < 75.0)
        {
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(gc->CreateBrush(wxBrush(gridCol)));
            for (double gx = startGx; gx <= br.m_x; gx += stepMm)
            {
                for (double gy = startGy; gy <= br.m_y; gy += stepMm)
                {
                    const auto sp = worldToScreen(gx, gy, sz);
                    gc->DrawEllipse(sp.m_x - 0.8, sp.m_y - 0.8, 1.6, 1.6);
                }
            }
        }

        if (!m_data || !m_data->valid)
        {
            wxFont emptyFont = GetFont();
            emptyFont.SetWeight(wxFONTWEIGHT_BOLD);
            emptyFont.SetPointSize(std::max(10, emptyFont.GetPointSize() + 1));
            gc->SetFont(emptyFont, pal.textSecondary);
            const wxString msg = wxString::FromUTF8("请在上方下拉中选择需要对照的工程原理图图纸");
            double tw = 0.0;
            double th = 0.0;
            gc->GetTextExtent(msg, &tw, &th);
            gc->DrawText(msg, (sz.x - tw) * 0.5, (sz.y - th) * 0.5);
            return;
        }

        const double baseStroke = std::clamp(m_zoom * 0.28, 1.1, 2.4);

        // Sheet border frame
        {
            const auto p0 = worldToScreen(m_data->minX - 6.0, m_data->minY - 6.0, sz);
            const auto p1 = worldToScreen(m_data->maxX + 6.0, m_data->maxY + 6.0, sz);
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.1)));
            gc->DrawRectangle(p0.m_x, p0.m_y, p1.m_x - p0.m_x, p1.m_y - p0.m_y);
        }

        // Hierarchical child sheet boxes
        for (const auto& box : m_data->sheets)
        {
            const auto p0 = worldToScreen(box.x, box.y, sz);
            const auto p1 = worldToScreen(box.x + box.w, box.y + box.h, sz);
            gc->SetBrush(gc->CreateBrush(wxBrush(symFillCol)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(busCol, std::max(1.2, baseStroke))));
            gc->DrawRoundedRectangle(p0.m_x, p0.m_y, p1.m_x - p0.m_x, p1.m_y - p0.m_y, 3.0);

            if (m_zoom >= 1.2 && !box.sheetName.empty())
            {
                wxFont sf = GetFont();
                sf.SetWeight(wxFONTWEIGHT_BOLD);
                sf.SetPointSize(std::clamp(static_cast<int>(m_zoom * 2.1), 8, 13));
                gc->SetFont(sf, textCol);
                gc->DrawText(wxString::FromUTF8(box.sheetName), p0.m_x + 4.0, p0.m_y + 3.0);
            }
        }

        // Free schematic polylines
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(symStrokeCol, baseStroke * 0.9)));
        for (const auto& poly : m_data->freePolys)
        {
            if (poly.pts.size() < 2)
                continue;
            std::vector<wxPoint2DDouble> pts;
            pts.reserve(poly.pts.size());
            for (const auto& p : poly.pts)
            {
                pts.push_back(worldToScreen(p.x, p.y, sz));
            }
            gc->StrokeLines(pts.size(), pts.data());
        }

        // Symbol instances
        const double refUpperLen = UpperAscii(m_hlRef).size();
        const std::string targetRefUpper = UpperAscii(m_hlRef);
        for (const auto& sym : m_data->symbols)
        {
            const bool isRefMatch = (refUpperLen > 0 && UpperAscii(sym.refDes) == targetRefUpper);
            const auto it = m_data->libSymbols.find(sym.libId);
            if (it != m_data->libSymbols.end())
            {
                const SchLibShapeDef& def = it->second;
                const wxColour bodyEdge   = isRefMatch ? refHlCol : symStrokeCol;
                const double   edgeW      = isRefMatch ? (baseStroke * 2.2) : (baseStroke * 1.25);

                gc->SetBrush(*wxTRANSPARENT_BRUSH);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(bodyEdge, edgeW)));
                for (const auto& r : def.rects)
                {
                    const auto a = TransformLibPtToSheet(sym, r.x1, r.y1);
                    const auto b = TransformLibPtToSheet(sym, r.x2, r.y2);
                    const auto sa = worldToScreen(a.x, a.y, sz);
                    const auto sb = worldToScreen(b.x, b.y, sz);
                    gc->DrawRectangle(std::min(sa.m_x, sb.m_x), std::min(sa.m_y, sb.m_y),
                                      std::max(2.0, std::abs(sb.m_x - sa.m_x)),
                                      std::max(2.0, std::abs(sb.m_y - sa.m_y)));
                }

                for (const auto& poly : def.polys)
                {
                    if (poly.pts.size() < 2)
                        continue;
                    std::vector<wxPoint2DDouble> pts;
                    pts.reserve(poly.pts.size());
                    for (const auto& p : poly.pts)
                    {
                        const auto wp = TransformLibPtToSheet(sym, p.x, p.y);
                        pts.push_back(worldToScreen(wp.x, wp.y, sz));
                    }
                    gc->StrokeLines(pts.size(), pts.data());
                }

                for (const auto& c : def.circles)
                {
                    const auto wp  = TransformLibPtToSheet(sym, c.cx, c.cy);
                    const auto sp  = worldToScreen(wp.x, wp.y, sz);
                    const double r = std::max(2.0, c.r * m_zoom);
                    gc->DrawEllipse(sp.m_x - r, sp.m_y - r, r * 2.0, r * 2.0);
                }

                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pinCol, std::max(1.0, baseStroke * 0.85))));
                for (const auto& pin : def.pins)
                {
                    const double rad = pin.angle * kDegToRad;
                    const double lx2 = pin.x + pin.length * std::cos(rad);
                    const double ly2 = pin.y + pin.length * std::sin(rad);
                    const auto   w1  = TransformLibPtToSheet(sym, pin.x, pin.y);
                    const auto   w2  = TransformLibPtToSheet(sym, lx2, ly2);
                    const auto   s1  = worldToScreen(w1.x, w1.y, sz);
                    const auto   s2  = worldToScreen(w2.x, w2.y, sz);
                    gc->StrokeLine(s1.m_x, s1.m_y, s2.m_x, s2.m_y);
                }

                if (isRefMatch)
                {
                    bool   hasSymBox = false;
                    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
                    auto expandBoxPt = [&](double sx, double sy)
                    {
                        if (!hasSymBox)
                        {
                            minX = maxX = sx;
                            minY = maxY = sy;
                            hasSymBox = true;
                        }
                        else
                        {
                            minX = std::min(minX, sx);
                            maxX = std::max(maxX, sx);
                            minY = std::min(minY, sy);
                            maxY = std::max(maxY, sy);
                        }
                    };
                    for (const auto& r : def.rects)
                    {
                        const auto a = TransformLibPtToSheet(sym, r.x1, r.y1);
                        const auto b = TransformLibPtToSheet(sym, r.x2, r.y2);
                        const auto sa = worldToScreen(a.x, a.y, sz);
                        const auto sb = worldToScreen(b.x, b.y, sz);
                        expandBoxPt(sa.m_x, sa.m_y);
                        expandBoxPt(sb.m_x, sb.m_y);
                    }
                    for (const auto& poly : def.polys)
                    {
                        for (const auto& p : poly.pts)
                        {
                            const auto wp = TransformLibPtToSheet(sym, p.x, p.y);
                            const auto sp = worldToScreen(wp.x, wp.y, sz);
                            expandBoxPt(sp.m_x, sp.m_y);
                        }
                    }
                    for (const auto& c : def.circles)
                    {
                        const auto wp = TransformLibPtToSheet(sym, c.cx, c.cy);
                        const auto sp = worldToScreen(wp.x, wp.y, sz);
                        const double rr = std::max(2.0, c.r * m_zoom);
                        expandBoxPt(sp.m_x - rr, sp.m_y - rr);
                        expandBoxPt(sp.m_x + rr, sp.m_y + rr);
                    }
                    if (!hasSymBox)
                    {
                        const auto sc = worldToScreen(sym.x, sym.y, sz);
                        const double hr = FromDIP(14);
                        expandBoxPt(sc.m_x - hr, sc.m_y - hr);
                        expandBoxPt(sc.m_x + hr, sc.m_y + hr);
                    }
                    const double pad = FromDIP(5);
                    wxColour fillCol(refHlCol.Red(), refHlCol.Green(), refHlCol.Blue(), 48);
                    gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(refHlCol, 2.2)));
                    gc->DrawRoundedRectangle(minX - pad, minY - pad,
                                             std::max(8.0, (maxX - minX) + pad * 2.0),
                                             std::max(8.0, (maxY - minY) + pad * 2.0),
                                             FromDIP(3));
                }
            }
            else
            {
                const auto sc = worldToScreen(sym.x, sym.y, sz);
                const double hr = std::max(4.0, 2.2 * m_zoom);
                gc->SetBrush(*wxTRANSPARENT_BRUSH);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(isRefMatch ? refHlCol : symStrokeCol, baseStroke * 1.25)));
                gc->DrawRectangle(sc.m_x - hr, sc.m_y - hr, hr * 2.0, hr * 2.0);
            }

            if (m_zoom >= 2.0 && !sym.refDes.empty() && sym.refDes[0] != '#')
            {
                wxFont rf = GetFont();
                rf.SetWeight(wxFONTWEIGHT_BOLD);
                rf.SetPointSize(std::clamp(static_cast<int>(m_zoom * 1.45), 7, 12));
                const double rx = sym.hasRefPos ? sym.refX : sym.x;
                const double ry = sym.hasRefPos ? sym.refY : (sym.y - 2.2);
                const auto   sp = worldToScreen(rx, ry, sz);
                gc->SetFont(rf, isRefMatch ? refHlCol : textCol);
                gc->DrawText(wxString::FromUTF8(sym.refDes), sp.m_x, sp.m_y);
            }
        }

        auto strokeWireWithHops = [&](const auto& w)
        {
            const bool isVertical = (std::abs(w.x1 - w.x2) < 1e-4) && (std::abs(w.y1 - w.y2) > 0.2);
            if (!isVertical)
            {
                const auto s1 = worldToScreen(w.x1, w.y1, sz);
                const auto s2 = worldToScreen(w.x2, w.y2, sz);
                gc->StrokeLine(s1.m_x, s1.m_y, s2.m_x, s2.m_y);
                return;
            }

            const double vx   = w.x1;
            const double yTop = std::min(w.y1, w.y2);
            const double yBot = std::max(w.y1, w.y2);
            std::vector<double> crossYs;
            for (const auto& ow : m_data->wires)
            {
                if (std::abs(ow.y1 - ow.y2) >= 1e-4 || std::abs(ow.x1 - ow.x2) <= 0.2)
                    continue;
                if (w.isBus && !ow.isBus)
                    continue;
                const double oxMin = std::min(ow.x1, ow.x2);
                const double oxMax = std::max(ow.x1, ow.x2);
                const double iy    = ow.y1;
                if (vx <= oxMin + 0.05 || vx >= oxMax - 0.05 || iy <= yTop + 0.05 || iy >= yBot - 0.05)
                    continue;
                bool hasJunction = false;
                for (const auto& j : m_data->junctions)
                {
                    if (std::abs(j.x - vx) < 0.15 && std::abs(j.y - iy) < 0.15)
                    {
                        hasJunction = true;
                        break;
                    }
                }
                if (!hasJunction)
                    crossYs.push_back(iy);
            }

            if (crossYs.empty())
            {
                const auto s1 = worldToScreen(w.x1, w.y1, sz);
                const auto s2 = worldToScreen(w.x2, w.y2, sz);
                gc->StrokeLine(s1.m_x, s1.m_y, s2.m_x, s2.m_y);
                return;
            }

            std::sort(crossYs.begin(), crossYs.end());
            std::vector<double> uniqueYs;
            for (double yv : crossYs)
            {
                if (uniqueYs.empty() || std::abs(yv - uniqueYs.back()) > 0.15)
                    uniqueYs.push_back(yv);
            }

            wxGraphicsPath path = gc->CreatePath();
            path.MoveToPoint(worldToScreen(vx, yTop, sz));
            double curY = yTop;
            constexpr double kPi = 3.14159265358979323846;
            for (size_t idx = 0; idx < uniqueYs.size(); ++idx)
            {
                const double iy = uniqueYs[idx];
                const double maxBefore = (iy - curY) * 0.85;
                const double maxAfter  = (idx + 1 < uniqueYs.size())
                                             ? ((uniqueYs[idx + 1] - iy) * 0.45)
                                             : ((yBot - iy) * 0.85);
                const double rMm = std::min({0.72, maxBefore, maxAfter});
                if (rMm < 0.15)
                    continue;
                path.AddLineToPoint(worldToScreen(vx, iy - rMm, sz));
                for (int s = 1; s <= 16; ++s)
                {
                    const double t = kPi * (static_cast<double>(s) / 16.0);
                    path.AddLineToPoint(worldToScreen(vx + rMm * std::sin(t), iy - rMm * std::cos(t), sz));
                }
                curY = iy + rMm;
            }
            path.AddLineToPoint(worldToScreen(vx, yBot, sz));
            gc->StrokePath(path);
        };

        // Wires & buses (non-highlighted pass then glowing highlight pass)
        for (size_t i = 0; i < m_data->wires.size(); ++i)
        {
            if (m_hlWireIndices.contains(i))
            {
                continue;
            }
            const auto& w = m_data->wires[i];
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(w.isBus ? busCol : wireCol,
                                                       w.isBus ? baseStroke * 2.0 : baseStroke)));
            strokeWireWithHops(w);
        }

        if (!m_hlWireIndices.empty())
        {
            const wxColour haloCol(netGlowCol.Red(), netGlowCol.Green(), netGlowCol.Blue(), 95);
            for (const size_t wi : m_hlWireIndices)
            {
                const auto& w = m_data->wires[wi];
                gc->SetBrush(*wxTRANSPARENT_BRUSH);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(haloCol, baseStroke * 4.8).Cap(wxCAP_ROUND)));
                strokeWireWithHops(w);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(netGlowCol, baseStroke * 2.1).Cap(wxCAP_ROUND)));
                strokeWireWithHops(w);
            }
        }

        // Junctions
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(gc->CreateBrush(wxBrush(wireCol)));
        const double jRad = std::clamp(m_zoom * 0.45, 2.0, 4.5);
        for (const auto& j : m_data->junctions)
        {
            const auto sp = worldToScreen(j.x, j.y, sz);
            gc->DrawEllipse(sp.m_x - jRad, sp.m_y - jRad, jRad * 2.0, jRad * 2.0);
        }

        // Net labels
        if (m_zoom >= 1.35)
        {
            wxFont lf = GetFont();
            lf.SetWeight(wxFONTWEIGHT_BOLD);
            lf.SetPointSize(std::clamp(static_cast<int>(m_zoom * 1.45), 7, 12));
            for (size_t i = 0; i < m_data->labels.size(); ++i)
            {
                const auto& lbl   = m_data->labels[i];
                const bool  isHl  = m_hlLabelIndices.contains(i);
                const auto  sp    = worldToScreen(lbl.x, lbl.y, sz);
                const wxString ws = wxString::FromUTF8(lbl.text);
                double tw = 0.0;
                double th = 0.0;
                gc->SetFont(lf, isHl ? pal.chromeBg : labelCol);
                gc->GetTextExtent(ws, &tw, &th);
                if (isHl)
                {
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(netGlowCol, 1.5)));
                    gc->SetBrush(gc->CreateBrush(wxBrush(netGlowCol)));
                    gc->DrawRoundedRectangle(sp.m_x - 3.0, sp.m_y - th * 0.5 - 2.0, tw + 6.0, th + 4.0, 3.0);
                    gc->SetFont(lf, wxColour(10, 14, 22));
                }
                else if (lbl.kind != SchLabelItem::Kind::Local)
                {
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(labelCol, 1.0)));
                    gc->SetBrush(gc->CreateBrush(wxBrush(pal.pillSlotBg)));
                    gc->DrawRoundedRectangle(sp.m_x - 2.0, sp.m_y - th * 0.5 - 1.0, tw + 4.0, th + 2.0, 2.0);
                    gc->SetFont(lf, labelCol);
                }
                gc->DrawText(ws, sp.m_x, sp.m_y - th * 0.5);
            }
        }
    }

    LIXTEEN_SCH_COMPARE_PANE*        m_owner = nullptr;
    std::shared_ptr<ParsedSheetData> m_data;
    std::string                      m_hlNet;
    std::string                      m_hlRef;
    std::unordered_set<size_t>       m_hlWireIndices;
    std::unordered_set<size_t>       m_hlLabelIndices;
    double                           m_zoom = 2.8;
    double                           m_panWorldX = 148.5;
    double                           m_panWorldY = 105.0;
    bool                             m_hasFit = false;
    bool                             m_panning = false;
    wxPoint                          m_panStartPt;
    wxPoint2DDouble                  m_panStartW;
};

LIXTEEN_SCH_COMPARE_PANE::LIXTEEN_SCH_COMPARE_PANE(wxWindow* aParent) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
{
    SetName(wxS("LixteenSkipTheme"));
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    m_darkTheme               = pal.dark;
    SetBackgroundColour(pal.chromeBg);

    m_headerBar = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(34)),
                              wxNO_BORDER | wxCLIP_CHILDREN);
    m_headerBar->SetName(wxS("LixteenSkipTheme"));
    m_headerBar->SetBackgroundStyle(wxBG_STYLE_PAINT);
    m_headerBar->SetBackgroundColour(pal.subBarBg);
    m_headerBar->Bind(wxEVT_PAINT, &LIXTEEN_SCH_COMPARE_PANE::onHeaderPaint, this);
    m_headerBar->Bind(wxEVT_SIZE, &LIXTEEN_SCH_COMPARE_PANE::onHeaderSize, this);

    m_sheetBtn = new MacToolbarButton(
        m_headerBar, wxID_ANY, wxString::FromUTF8("选择对比图纸"),
        MacIconId::Schematic, MacButtonVariant::Capsule);
    m_sheetBtn->SetHasDropdown(true);
    m_sheetBtn->SetSemanticTint(MacSemanticTint::Teal);
    m_sheetBtn->SetOnSubBar(true);
    m_sheetBtn->SetMinHeightDip(26);
    m_sheetBtn->SetToolTip(wxString::FromUTF8("切换右侧参考对比的原理图图纸（支持跨页 / 跨项目）"));
    m_sheetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showSheetSelectorMenu(); });

    m_syncBtn = new MacToolbarButton(
        m_headerBar, wxID_ANY, wxString::FromUTF8("联动高亮"),
        MacIconId::HighlightNet, MacButtonVariant::Capsule);
    m_syncBtn->SetSemanticTint(MacSemanticTint::Teal);
    m_syncBtn->SetOnSubBar(true);
    m_syncBtn->SetMinHeightDip(26);
    m_syncBtn->SetActive(m_syncHighlight);
    m_syncBtn->SetStatusDot(true, m_syncHighlight);
    m_syncBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SetSyncHighlightEnabled(!m_syncHighlight); });

    m_fitBtn = new MacToolbarButton(
        m_headerBar, wxID_ANY, wxString::FromUTF8("全景"),
        MacIconId::ZoomFit, MacButtonVariant::Ghost);
    m_fitBtn->SetOnSubBar(true);
    m_fitBtn->SetMinHeightDip(26);
    m_fitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ZoomFit(); });

    m_promoteBtn = new MacToolbarButton(
        m_headerBar, wxID_ANY, wxString::FromUTF8("设为主页"),
        MacIconId::DocumentSheet, MacButtonVariant::Ghost);
    m_promoteBtn->SetSemanticTint(MacSemanticTint::Blue);
    m_promoteBtn->SetOnSubBar(true);
    m_promoteBtn->SetMinHeightDip(26);
    m_promoteBtn->SetToolTip(wxString::FromUTF8("将当前参考图纸打开到左侧主编辑原理图窗口"));
    m_promoteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_onPromoteToPrimary && !m_currentSheetPath.empty())
        {
            m_onPromoteToPrimary(m_currentProjectPath, m_currentSheetPath);
        }
    });

    m_closeBtn = new MacToolbarButton(
        m_headerBar, wxID_ANY, wxString::FromUTF8("✕ 关闭"),
        MacIconId::None, MacButtonVariant::DangerSoft);
    m_closeBtn->SetSemanticTint(MacSemanticTint::Red);
    m_closeBtn->SetOnSubBar(true);
    m_closeBtn->SetMinHeightDip(26);
    m_closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_onCloseRequested)
        {
            m_onCloseRequested();
        }
    });

    auto* hdrSizer = new wxBoxSizer(wxHORIZONTAL);
    hdrSizer->AddSpacer(FromDIP(8));
    hdrSizer->Add(m_sheetBtn, 0, wxALIGN_CENTER_VERTICAL);
    hdrSizer->AddSpacer(FromDIP(6));
    hdrSizer->Add(m_syncBtn, 0, wxALIGN_CENTER_VERTICAL);
    hdrSizer->AddStretchSpacer(1);
    hdrSizer->Add(m_fitBtn, 0, wxALIGN_CENTER_VERTICAL);
    hdrSizer->AddSpacer(FromDIP(4));
    hdrSizer->Add(m_promoteBtn, 0, wxALIGN_CENTER_VERTICAL);
    hdrSizer->AddSpacer(FromDIP(4));
    hdrSizer->Add(m_closeBtn, 0, wxALIGN_CENTER_VERTICAL);
    hdrSizer->AddSpacer(FromDIP(8));
    m_headerBar->SetSizer(hdrSizer);

    m_canvas = new CanvasPanel(this, this);

    auto* root = new wxBoxSizer(wxVERTICAL);
    root->Add(m_headerBar, 0, wxEXPAND);
    root->Add(m_canvas, 1, wxEXPAND);
    SetSizer(root);
}

bool LIXTEEN_SCH_COMPARE_PANE::LoadSheetFile(const std::filesystem::path& aPath, const std::string& aDisplayTitle)
{
    m_currentSheetPath = aPath;
    for (const auto& e : m_entries)
    {
        if (e.sheetPath == aPath)
        {
            m_currentProjectPath = e.projectPath;
            break;
        }
    }
    m_currentTitle = !aDisplayTitle.empty()
                             ? aDisplayTitle
                             : std::string(aPath.stem().empty() ? aPath.filename().string()
                                                                : aPath.stem().string());
    updateSheetButtonLabel();

    auto parsed = std::make_shared<ParsedSheetData>();
    std::ifstream ifs(aPath, std::ios::binary);
    if (!ifs.is_open())
    {
        m_canvas->SetSheetData(parsed);
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string src = ss.str();

    const auto          tokens = TokenizeSExpr(src);
    size_t              pos    = 0;
    const SchSExprNode  root   = ParseSExprList(tokens, pos, 0);
    if (root.children.empty())
    {
        m_canvas->SetSheetData(parsed);
        return false;
    }

    double minX = std::numeric_limits<double>::max();
    double minY = std::numeric_limits<double>::max();
    double maxX = std::numeric_limits<double>::lowest();
    double maxY = std::numeric_limits<double>::lowest();
    auto expand = [&](double aX, double aY)
    {
        minX = std::min(minX, aX);
        minY = std::min(minY, aY);
        maxX = std::max(maxX, aX);
        maxY = std::max(maxY, aY);
    };

    for (const auto& ch : root.children)
    {
        if (ch.children.empty())
            continue;
        const std::string& h = ch.Head();

        if (h == "lib_symbols")
        {
            for (const auto& symNode : ch.children)
            {
                if (!symNode.children.empty() && symNode.Head() == "symbol" && symNode.children.size() >= 2)
                {
                    SchLibShapeDef def;
                    CollectLibSymbolGeometry(symNode, def);
                    parsed->libSymbols[symNode.children[1].atom] = std::move(def);
                }
            }
        }
        else if (h == "wire" || h == "bus")
        {
            if (const SchSExprNode* pts = FindChild(ch, "pts"))
            {
                std::vector<SchPoint> linePts;
                for (const auto& p : pts->children)
                {
                    if (!p.children.empty() && p.Head() == "xy")
                    {
                        SchPoint pt;
                        if (ParseDoubleAtom(p, 1, pt.x) && ParseDoubleAtom(p, 2, pt.y))
                        {
                            linePts.push_back(pt);
                            expand(pt.x, pt.y);
                        }
                    }
                }
                for (size_t i = 1; i < linePts.size(); ++i)
                {
                    parsed->wires.push_back(
                        {linePts[i - 1].x, linePts[i - 1].y, linePts[i].x, linePts[i].y, (h == "bus")});
                }
            }
        }
        else if (h == "polyline")
        {
            if (const SchSExprNode* pts = FindChild(ch, "pts"))
            {
                SchSymPoly poly;
                for (const auto& p : pts->children)
                {
                    if (!p.children.empty() && p.Head() == "xy")
                    {
                        SchPoint pt;
                        if (ParseDoubleAtom(p, 1, pt.x) && ParseDoubleAtom(p, 2, pt.y))
                        {
                            poly.pts.push_back(pt);
                            expand(pt.x, pt.y);
                        }
                    }
                }
                if (poly.pts.size() >= 2)
                {
                    parsed->freePolys.push_back(std::move(poly));
                }
            }
        }
        else if (h == "junction")
        {
            SchPoint j;
            ParseAtNode(ch, j.x, j.y);
            parsed->junctions.push_back(j);
            expand(j.x, j.y);
        }
        else if (h == "no_connect")
        {
            SchPoint nc;
            ParseAtNode(ch, nc.x, nc.y);
            parsed->noConnects.push_back(nc);
            expand(nc.x, nc.y);
        }
        else if (h == "label" || h == "global_label" || h == "hierarchical_label")
        {
            if (ch.children.size() >= 2)
            {
                SchLabelItem item;
                item.text = ch.children[1].atom;
                if (h == "global_label")
                    item.kind = SchLabelItem::Kind::Global;
                else if (h == "hierarchical_label")
                    item.kind = SchLabelItem::Kind::Hierarchical;
                ParseAtNode(ch, item.x, item.y, &item.angle);
                expand(item.x, item.y);
                parsed->labels.push_back(std::move(item));
            }
        }
        else if (h == "symbol")
        {
            SchPlacedSymbol sym;
            if (const SchSExprNode* lid = FindChild(ch, "lib_id"))
            {
                if (lid->children.size() >= 2)
                    sym.libId = lid->children[1].atom;
            }
            ParseAtNode(ch, sym.x, sym.y, &sym.angle);
            if (const SchSExprNode* mir = FindChild(ch, "mirror"))
            {
                if (mir->children.size() >= 2)
                {
                    sym.mirrorX = (mir->children[1].atom == "x");
                    sym.mirrorY = (mir->children[1].atom == "y");
                }
            }
            for (const auto& prop : ch.children)
            {
                if (!prop.children.empty() && prop.Head() == "property" && prop.children.size() >= 3)
                {
                    const std::string& pKey = prop.children[1].atom;
                    const std::string& pVal = prop.children[2].atom;
                    if (pKey == "Reference")
                    {
                        sym.refDes = pVal;
                        ParseAtNode(prop, sym.refX, sym.refY);
                        sym.hasRefPos = true;
                    }
                    else if (pKey == "Value")
                    {
                        sym.value = pVal;
                        ParseAtNode(prop, sym.valX, sym.valY);
                        sym.hasValPos = true;
                    }
                }
            }
            expand(sym.x - 4.0, sym.y - 4.0);
            expand(sym.x + 4.0, sym.y + 4.0);
            parsed->symbols.push_back(std::move(sym));
        }
        else if (h == "sheet")
        {
            SchSheetBox box;
            ParseAtNode(ch, box.x, box.y);
            if (const SchSExprNode* szNode = FindChild(ch, "size"))
            {
                ParseDoubleAtom(*szNode, 1, box.w);
                ParseDoubleAtom(*szNode, 2, box.h);
            }
            for (const auto& prop : ch.children)
            {
                if (!prop.children.empty() && prop.Head() == "property" && prop.children.size() >= 3)
                {
                    if (prop.children[1].atom == "Sheetname")
                        box.sheetName = prop.children[2].atom;
                    else if (prop.children[1].atom == "Sheetfile")
                        box.sheetFile = prop.children[2].atom;
                }
            }
            expand(box.x, box.y);
            expand(box.x + box.w, box.y + box.h);
            parsed->sheets.push_back(std::move(box));
        }
    }

    if (minX < maxX && minY < maxY)
    {
        parsed->minX  = minX;
        parsed->minY  = minY;
        parsed->maxX  = maxX;
        parsed->maxY  = maxY;
        parsed->valid = true;
    }
    else if (!root.children.empty() && root.Head() == "kicad_sch")
    {
        parsed->minX  = 0.0;
        parsed->minY  = 0.0;
        parsed->maxX  = 297.0;
        parsed->maxY  = 210.0;
        parsed->valid = true;
    }
    m_canvas->SetSheetData(parsed);
    return parsed->valid;
}

bool LIXTEEN_SCH_COMPARE_PANE::HasValidSheet() const
{
    return m_canvas && m_canvas->HasValidData();
}

size_t LIXTEEN_SCH_COMPARE_PANE::GetLoadedSymbolCount() const
{
    return m_canvas ? m_canvas->SymbolCount() : 0;
}

void LIXTEEN_SCH_COMPARE_PANE::SetAvailableSheets(std::vector<SplitCompareSheetEntry> aEntries)
{
    m_entries = std::move(aEntries);
    updateSheetButtonLabel();
}

void LIXTEEN_SCH_COMPARE_PANE::SetHighlightedNet(const std::string& aNetName)
{
    m_highlightedNet = aNetName;
    if (m_syncHighlight && m_canvas)
    {
        m_canvas->SetHighlightedNet(aNetName);
    }
}

void LIXTEEN_SCH_COMPARE_PANE::SetHighlightedRef(const std::string& aRefDes)
{
    m_highlightedRef = aRefDes;
    if (m_syncHighlight && m_canvas)
    {
        m_canvas->SetHighlightedRef(aRefDes);
    }
}

void LIXTEEN_SCH_COMPARE_PANE::ZoomFit()
{
    if (m_canvas)
    {
        m_canvas->ZoomFit();
    }
}

void LIXTEEN_SCH_COMPARE_PANE::SetSyncHighlightEnabled(bool aEnabled)
{
    m_syncHighlight = aEnabled;
    if (m_syncBtn)
    {
        m_syncBtn->SetActive(aEnabled);
        m_syncBtn->SetStatusDot(true, aEnabled);
    }
    if (m_canvas)
    {
        m_canvas->SetHighlightedNet(aEnabled ? m_highlightedNet : std::string{});
        m_canvas->SetHighlightedRef(aEnabled ? m_highlightedRef : std::string{});
    }
}

void LIXTEEN_SCH_COMPARE_PANE::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.chromeBg);
    if (m_headerBar)
    {
        m_headerBar->SetBackgroundColour(pal.subBarBg);
        m_headerBar->Refresh();
    }
    for (MacToolbarButton* btn : {m_sheetBtn, m_syncBtn, m_fitBtn, m_promoteBtn, m_closeBtn})
    {
        if (btn)
        {
            btn->ApplyTheme(aDark);
        }
    }
    if (m_canvas)
    {
        m_canvas->Refresh();
    }
    Refresh();
}

void LIXTEEN_SCH_COMPARE_PANE::updateSheetButtonLabel()
{
    if (!m_sheetBtn)
    {
        return;
    }
    if (m_currentTitle.empty())
    {
        m_sheetBtn->SetLabel(wxString::FromUTF8("选择对比图纸"));
    }
    else
    {
        wxString lbl = wxString::FromUTF8("对照：" + m_currentTitle);
        if (lbl.Length() > 26)
        {
            lbl = lbl.Left(25) + wxString::FromUTF8("…");
        }
        m_sheetBtn->SetLabel(lbl);
    }
    if (m_headerBar)
    {
        m_headerBar->Layout();
    }
}

void LIXTEEN_SCH_COMPARE_PANE::showSheetSelectorMenu()
{
    if (!m_sheetBtn || m_entries.empty())
    {
        return;
    }

    std::vector<LixteenMenuEntry> items;
    std::string                   lastProject;
    for (const auto& entry : m_entries)
    {
        if (entry.projectName != lastProject)
        {
            if (!lastProject.empty())
            {
                LixteenMenuEntry sep;
                sep.kind = LixteenMenuEntry::Kind::Separator;
                items.push_back(std::move(sep));
            }
            lastProject = entry.projectName;
            LixteenMenuEntry hdr;
            hdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
            hdr.label = wxString::FromUTF8("工程：" + entry.projectName);
            hdr.tint  = MacSemanticTint::Teal;
            items.push_back(std::move(hdr));
        }

        LixteenMenuEntry item;
        item.kind      = LixteenMenuEntry::Kind::Action;
        item.label     = wxString::FromUTF8(entry.sheetTitle);
        item.icon      = MacIconId::Schematic;
        item.tint      = MacSemanticTint::Teal;
        item.checkable = true;
        item.radio     = true;
        item.checked   = (!m_currentSheetPath.empty() && entry.sheetPath == m_currentSheetPath);
        item.action    = [this, pf = entry.projectPath, sp = entry.sheetPath, st = entry.sheetTitle]()
        {
            m_currentProjectPath = pf;
            LoadSheetFile(sp, st);
            if (m_onSelectSheet)
            {
                m_onSelectSheet(pf, sp);
            }
        };
        items.push_back(std::move(item));
    }

    ShowLixteenPopupMenu(m_sheetBtn, items);
}

void LIXTEEN_SCH_COMPARE_PANE::onHeaderSize(wxSizeEvent& aEvt)
{
    if (m_headerBar)
    {
        m_headerBar->Layout();
        m_headerBar->Refresh();
    }
    aEvt.Skip();
}

void LIXTEEN_SCH_COMPARE_PANE::onHeaderPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(m_headerBar);
    const wxSize          sz = m_headerBar->GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }
    const MacThemePalette pal = GetMacPalette(m_darkTheme);
    dc.SetBackground(wxBrush(pal.subBarBg));
    dc.Clear();
    dc.SetPen(wxPen(pal.hairline, 1));
    dc.DrawLine(0, sz.y - 1, sz.x, sz.y - 1);
}

LIXTEEN_WORKSPACE_STAGE::LIXTEEN_WORKSPACE_STAGE(wxWindow* aParent) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                wxNO_BORDER | wxCLIP_CHILDREN | wxFULL_REPAINT_ON_RESIZE)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    m_darkTheme               = pal.dark;
    SetBackgroundColour(pal.chromeBg);

    m_primarySlot = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
    m_primarySlot->SetName(wxS("LixteenSkipTheme"));
    m_primarySlot->SetBackgroundColour(pal.chromeBg);

    m_comparePane = new LIXTEEN_SCH_COMPARE_PANE(this);
    m_comparePane->Hide();
    m_comparePane->SetOnCloseRequested([this]()
    {
        if (m_onCloseSplit)
        {
            m_onCloseSplit();
        }
    });

    m_pcbSplitPane = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
    m_pcbSplitPane->SetName(wxS("LixteenSkipTheme"));
    m_pcbSplitPane->SetBackgroundColour(pal.chromeBg);
    m_pcbSplitPane->Hide();

    m_pcbHeaderBar = new wxPanel(m_pcbSplitPane, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(34)),
                                 wxNO_BORDER | wxCLIP_CHILDREN | wxFULL_REPAINT_ON_RESIZE);
    m_pcbHeaderBar->SetName(wxS("LixteenSkipTheme"));
    m_pcbHeaderBar->SetBackgroundStyle(wxBG_STYLE_PAINT);
    m_pcbHeaderBar->SetBackgroundColour(pal.subBarBg);
    m_pcbHeaderBar->Bind(wxEVT_PAINT, &LIXTEEN_WORKSPACE_STAGE::onPcbHeaderPaint, this);

    m_pcbPropBtn = new MacToolbarButton(
        m_pcbHeaderBar, wxID_ANY, wxString::FromUTF8("属性"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_pcbPropBtn->SetSemanticTint(MacSemanticTint::Blue);
    m_pcbPropBtn->SetOnSubBar(true);
    m_pcbPropBtn->SetMinHeightDip(26);
    m_pcbPropBtn->SetStatusDot(true, m_splitPropShown);
    m_pcbPropBtn->SetActive(m_splitPropShown);
    m_pcbPropBtn->SetToolTip(wxString::FromUTF8("在分屏右侧展开或收起精简属性面板"));
    m_pcbPropBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_onToggleSplitProp)
        {
            m_onToggleSplitProp();
        }
    });

    m_pcbFocusBtn = new MacToolbarButton(
        m_pcbHeaderBar, wxID_ANY, wxString::FromUTF8("全屏编辑 PCB"),
        MacIconId::PcbBoard, MacButtonVariant::Capsule);
    m_pcbFocusBtn->SetSemanticTint(MacSemanticTint::Green);
    m_pcbFocusBtn->SetOnSubBar(true);
    m_pcbFocusBtn->SetMinHeightDip(26);
    m_pcbFocusBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_onFocusPcbFull)
        {
            m_onFocusPcbFull();
        }
    });

    m_pcbCloseBtn = new MacToolbarButton(
        m_pcbHeaderBar, wxID_ANY, wxString::FromUTF8("✕ 退出分屏"),
        MacIconId::None, MacButtonVariant::DangerSoft);
    m_pcbCloseBtn->SetSemanticTint(MacSemanticTint::Red);
    m_pcbCloseBtn->SetOnSubBar(true);
    m_pcbCloseBtn->SetMinHeightDip(26);
    m_pcbCloseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_onCloseSplit)
        {
            m_onCloseSplit();
        }
    });

    auto* pcbHdrSizer = new wxBoxSizer(wxHORIZONTAL);
    pcbHdrSizer->AddStretchSpacer(1);
    pcbHdrSizer->Add(m_pcbPropBtn, 0, wxALIGN_CENTER_VERTICAL);
    pcbHdrSizer->AddSpacer(FromDIP(4));
    pcbHdrSizer->Add(m_pcbFocusBtn, 0, wxALIGN_CENTER_VERTICAL);
    pcbHdrSizer->AddSpacer(FromDIP(4));
    pcbHdrSizer->Add(m_pcbCloseBtn, 0, wxALIGN_CENTER_VERTICAL);
    pcbHdrSizer->AddSpacer(FromDIP(8));
    m_pcbHeaderBar->SetSizer(pcbHdrSizer);

    m_pcbEmbedSlot = new wxPanel(m_pcbSplitPane, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
    m_pcbEmbedSlot->SetName(wxS("LixteenSkipTheme"));
    m_pcbEmbedSlot->SetBackgroundColour(pal.chromeBg);

    auto* pcbPaneSizer = new wxBoxSizer(wxVERTICAL);
    pcbPaneSizer->Add(m_pcbHeaderBar, 0, wxEXPAND);
    pcbPaneSizer->Add(m_pcbEmbedSlot, 1, wxEXPAND);
    m_pcbSplitPane->SetSizer(pcbPaneSizer);

    Bind(wxEVT_SIZE, &LIXTEEN_WORKSPACE_STAGE::onSize, this);
    Bind(wxEVT_PAINT, &LIXTEEN_WORKSPACE_STAGE::onPaint, this);
    Bind(wxEVT_LEFT_DOWN, &LIXTEEN_WORKSPACE_STAGE::onLeftDown, this);
    Bind(wxEVT_LEFT_UP, &LIXTEEN_WORKSPACE_STAGE::onLeftUp, this);
    Bind(wxEVT_MOTION, &LIXTEEN_WORKSPACE_STAGE::onMotion, this);
    Bind(wxEVT_SET_CURSOR, [this](wxSetCursorEvent& aEvt)
    {
        if (m_draggingSash != DragSash::None)
        {
            aEvt.SetCursor(wxCursor(m_splitMode == WorkbenchSplitMode::SchPcbVertical
                                        ? wxCURSOR_SIZENS
                                        : wxCURSOR_SIZEWE));
            return;
        }
        const wxPoint scrPt = wxGetMousePosition();
        if (wxFindWindowAtPoint(scrPt) == this && hitTestSash(ScreenToClient(scrPt)) != DragSash::None)
        {
            aEvt.SetCursor(wxCursor(m_splitMode == WorkbenchSplitMode::SchPcbVertical
                                        ? wxCURSOR_SIZENS
                                        : wxCURSOR_SIZEWE));
            return;
        }
        aEvt.Skip();
    });
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &LIXTEEN_WORKSPACE_STAGE::onCaptureLost, this);
    Bind(wxEVT_LEAVE_WINDOW, &LIXTEEN_WORKSPACE_STAGE::onLeave, this);
}

void LIXTEEN_WORKSPACE_STAGE::SetSplitMode(WorkbenchSplitMode aMode)
{
    if (m_splitMode == aMode)
    {
        SyncChildBounds();
        Update();
        return;
    }
    m_splitMode = aMode;
    SyncChildBounds();
}

void LIXTEEN_WORKSPACE_STAGE::AttachLivePcbPlayer(KIWAY_PLAYER* aPcbPlayer)
{
    if (!aPcbPlayer || !m_pcbEmbedSlot)
    {
        return;
    }
    m_attachedPcbPlayer = aPcbPlayer;
    UpdateLivePcbTitle(aPcbPlayer->GetActiveViewFileName());
    aPcbPlayer->SetEmbeddedInWorkbench(true, m_pcbEmbedSlot);

#ifdef __WXMSW__
    if (HWND hwnd = static_cast<HWND>(aPcbPlayer->GetHWND());
        hwnd && m_pcbEmbedSlot->GetHandle())
    {
        HWND targetParent = static_cast<HWND>(m_pcbEmbedSlot->GetHandle());
        if (::GetParent(hwnd) != targetParent)
        {
            ::SetParent(hwnd, targetParent);
        }
    }
#elif defined(__WXOSX__)
    lixteen::wb::LixteenMacPrepareEmbeddedChildFrame(aPcbPlayer);
#else
    if (aPcbPlayer->GetParent() != m_pcbEmbedSlot)
    {
        aPcbPlayer->Reparent(m_pcbEmbedSlot);
    }
#endif

    SyncChildBounds();
#ifndef __WXOSX__
    if (!aPcbPlayer->IsShown())
    {
        aPcbPlayer->Show(true);
    }
#endif

    if (EDA_DRAW_FRAME* drawFrame = dynamic_cast<EDA_DRAW_FRAME*>(aPcbPlayer))
    {
        if (EDA_DRAW_PANEL_GAL* canvas = drawFrame->GetCanvas())
        {
            wxWindowRef canvasRef(canvas);
            CallAfter([canvasRef]()
            {
                if (canvasRef && canvasRef->IsShownOnScreen())
                {
                    if (auto* gal = dynamic_cast<EDA_DRAW_PANEL_GAL*>(canvasRef.get()))
                    {
                        gal->StartDrawing();
                        gal->Refresh();
                    }
                }
            });
        }
    }
}

void LIXTEEN_WORKSPACE_STAGE::DetachLivePcbPlayer(KIWAY_PLAYER* aPcbPlayer, wxWindow* aRestoreTab)
{
    if (aPcbPlayer && aRestoreTab)
    {
        aPcbPlayer->SetEmbeddedInWorkbench(true, aRestoreTab);
#ifdef __WXMSW__
        if (HWND hwnd = static_cast<HWND>(aPcbPlayer->GetHWND());
            hwnd && aRestoreTab->GetHandle())
        {
            HWND targetParent = static_cast<HWND>(aRestoreTab->GetHandle());
            if (::GetParent(hwnd) != targetParent)
            {
                ::SetParent(hwnd, targetParent);
            }
        }
#elif defined(__WXOSX__)
        lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(aPcbPlayer);
#else
        if (aPcbPlayer->GetParent() != aRestoreTab)
        {
            aPcbPlayer->Reparent(aRestoreTab);
        }
#endif
    }
    m_attachedPcbPlayer = nullptr;
    SyncChildBounds();
}

void LIXTEEN_WORKSPACE_STAGE::UpdateLivePcbTitle(const wxString& aBoardTitle)
{
    wxString title = aBoardTitle;
    if (title.IsEmpty())
    {
        title = wxString::FromUTF8("PCB 实时联动视图");
    }
    else
    {
        const size_t sep = title.find_last_of(wxS("\\/"));
        if (sep != wxString::npos)
        {
            title = title.Mid(sep + 1);
        }
        title = wxString::FromUTF8("PCB 实时对照 · ") + title;
    }
    if (m_pcbTitle != title)
    {
        m_pcbTitle = title;
        if (m_pcbHeaderBar)
        {
            m_pcbHeaderBar->Refresh();
        }
    }
}

void LIXTEEN_WORKSPACE_STAGE::SetSplitPropShown(bool aShown)
{
    m_splitPropShown = aShown;
    if (m_pcbPropBtn)
    {
        m_pcbPropBtn->SetStatusDot(true, aShown);
        m_pcbPropBtn->SetActive(aShown);
        m_pcbPropBtn->Refresh(false);
    }
}

void LIXTEEN_WORKSPACE_STAGE::ApplyTheme(bool aDark)
{
    m_darkTheme               = aDark;
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.chromeBg);
    if (m_primarySlot)
    {
        m_primarySlot->SetBackgroundColour(pal.chromeBg);
    }
    if (m_comparePane)
    {
        m_comparePane->ApplyTheme(aDark);
    }
    if (m_pcbSplitPane)
    {
        m_pcbSplitPane->SetBackgroundColour(pal.chromeBg);
    }
    if (m_pcbHeaderBar)
    {
        m_pcbHeaderBar->SetBackgroundColour(pal.subBarBg);
        m_pcbHeaderBar->Refresh();
    }
    if (m_pcbEmbedSlot)
    {
        m_pcbEmbedSlot->SetBackgroundColour(pal.chromeBg);
    }
    if (m_pcbPropBtn)
    {
        m_pcbPropBtn->ApplyTheme(aDark);
    }
    if (m_pcbFocusBtn)
    {
        m_pcbFocusBtn->ApplyTheme(aDark);
    }
    if (m_pcbCloseBtn)
    {
        m_pcbCloseBtn->ApplyTheme(aDark);
    }
    Refresh();
}

void LIXTEEN_WORKSPACE_STAGE::SyncChildBounds()
{
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0 || !m_primarySlot)
    {
        return;
    }

    const int sashPx = FromDIP(5);
    m_sashRect1      = wxRect();
    m_sashRect2      = wxRect();

    const bool showCompare = (m_splitMode == WorkbenchSplitMode::DualSchematic ||
                              m_splitMode == WorkbenchSplitMode::TripleSchSchPcb);
    const bool showPcb     = (m_splitMode == WorkbenchSplitMode::SchPcbHorizontal ||
                              m_splitMode == WorkbenchSplitMode::SchPcbVertical ||
                              m_splitMode == WorkbenchSplitMode::TripleSchSchPcb);

    if (m_comparePane && m_comparePane->IsShown() != showCompare)
    {
        m_comparePane->Show(showCompare);
    }
    if (m_pcbSplitPane && m_pcbSplitPane->IsShown() != showPcb)
    {
        m_pcbSplitPane->Show(showPcb);
    }

    if (m_splitMode == WorkbenchSplitMode::Single)
    {
        m_primarySlot->SetSize(0, 0, sz.x, sz.y);
    }
    else if (m_splitMode == WorkbenchSplitMode::SchPcbHorizontal)
    {
        const int minPane = std::min(sz.x / 4, FromDIP(180));
        const int leftW   = std::clamp(static_cast<int>(std::lround(sz.x * m_ratioH)),
                                       minPane, std::max(minPane, sz.x - sashPx - minPane));
        const int rightX  = leftW + sashPx;
        const int rightW  = std::max(80, sz.x - rightX);

        m_primarySlot->SetSize(0, 0, leftW, sz.y);
        m_sashRect1 = wxRect(leftW, 0, sashPx, sz.y);
        if (m_pcbSplitPane)
        {
            m_pcbSplitPane->SetSize(rightX, 0, rightW, sz.y);
        }
    }
    else if (m_splitMode == WorkbenchSplitMode::SchPcbVertical)
    {
        const int minPane = std::min(sz.y / 4, FromDIP(140));
        const int topH    = std::clamp(static_cast<int>(std::lround(sz.y * m_ratioV)),
                                       minPane, std::max(minPane, sz.y - sashPx - minPane));
        const int botY    = topH + sashPx;
        const int botH    = std::max(80, sz.y - botY);

        m_primarySlot->SetSize(0, 0, sz.x, topH);
        m_sashRect1 = wxRect(0, topH, sz.x, sashPx);
        if (m_pcbSplitPane)
        {
            m_pcbSplitPane->SetSize(0, botY, sz.x, botH);
        }
    }
    else if (m_splitMode == WorkbenchSplitMode::DualSchematic)
    {
        const int minPane = std::min(sz.x / 4, FromDIP(180));
        const int leftW   = std::clamp(static_cast<int>(std::lround(sz.x * m_ratioH)),
                                       minPane, std::max(minPane, sz.x - sashPx - minPane));
        const int rightX  = leftW + sashPx;
        const int rightW  = std::max(80, sz.x - rightX);

        m_primarySlot->SetSize(0, 0, leftW, sz.y);
        m_sashRect1 = wxRect(leftW, 0, sashPx, sz.y);
        if (m_comparePane)
        {
            m_comparePane->SetSize(rightX, 0, rightW, sz.y);
        }
    }
    else  // TripleSchSchPcb
    {
        const int minPane = std::min(sz.x / 5, FromDIP(150));
        const int w1      = std::clamp(static_cast<int>(std::lround(sz.x * m_tripleRatio1)),
                                       minPane, std::max(minPane, sz.x - 2 * minPane - 2 * sashPx));
        const int x2      = w1 + sashPx;
        const int split2  = std::clamp(static_cast<int>(std::lround(sz.x * m_tripleRatio2)),
                                       x2 + minPane, std::max(x2 + minPane, sz.x - sashPx - minPane));
        const int w2      = std::max(80, split2 - x2);
        const int x3      = split2 + sashPx;
        const int w3      = std::max(80, sz.x - x3);

        m_primarySlot->SetSize(0, 0, w1, sz.y);
        m_sashRect1 = wxRect(w1, 0, sashPx, sz.y);
        if (m_comparePane)
        {
            m_comparePane->SetSize(x2, 0, w2, sz.y);
        }
        m_sashRect2 = wxRect(split2, 0, sashPx, sz.y);
        if (m_pcbSplitPane)
        {
            m_pcbSplitPane->SetSize(x3, 0, w3, sz.y);
        }
    }

    m_primarySlot->Layout();
    for (wxWindow* ch : m_primarySlot->GetChildren())
    {
        if (ch)
        {
            ch->SetSize(m_primarySlot->GetClientSize());
            ch->Layout();
        }
    }

    if (showCompare && m_comparePane)
    {
        m_comparePane->Layout();
    }
    if (showPcb && m_pcbSplitPane && m_pcbEmbedSlot)
    {
        m_pcbSplitPane->Layout();
        if (m_attachedPcbPlayer)
        {
            const wxSize slotSz = m_pcbEmbedSlot->GetClientSize();
            if (slotSz.x > 0 && slotSz.y > 0)
            {
#ifdef __WXOSX__
                lixteen::wb::LixteenMacSyncEmbeddedChildFrame(
                    m_pcbEmbedSlot, m_attachedPcbPlayer, wxRect(0, 0, slotSz.x, slotSz.y), true);
#else
                m_attachedPcbPlayer->SetSize(0, 0, slotSz.x, slotSz.y);
#endif
                m_attachedPcbPlayer->GetAuiManager().Update();
            }
        }
    }
#ifdef __WXOSX__
    else if (m_attachedPcbPlayer)
    {
        lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(m_attachedPcbPlayer);
    }
#endif
    Refresh();
}

LIXTEEN_WORKSPACE_STAGE::DragSash LIXTEEN_WORKSPACE_STAGE::hitTestSash(const wxPoint& aPos) const
{
    if (!m_sashRect1.IsEmpty() && wxRect(m_sashRect1).Inflate(FromDIP(2)).Contains(aPos))
    {
        return DragSash::Sash1;
    }
    if (!m_sashRect2.IsEmpty() && wxRect(m_sashRect2).Inflate(FromDIP(2)).Contains(aPos))
    {
        return DragSash::Sash2;
    }
    return DragSash::None;
}

void LIXTEEN_WORKSPACE_STAGE::onSize(wxSizeEvent& aEvt)
{
    SyncChildBounds();
    aEvt.Skip();
}

void LIXTEEN_WORKSPACE_STAGE::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const wxSize          sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }
    const MacThemePalette pal = GetMacPalette(m_darkTheme);
    dc.SetBackground(wxBrush(pal.chromeBg));
    dc.Clear();

    auto drawSash = [&](const wxRect& rc, bool hot)
    {
        if (rc.IsEmpty())
            return;
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(hot ? pal.accentBlueSoftBg : pal.chromeBg));
        dc.DrawRectangle(rc);

        const wxColour lineCol = hot ? pal.accentBlue : pal.hairline;
        dc.SetPen(wxPen(lineCol, 1));
        if (m_splitMode == WorkbenchSplitMode::SchPcbVertical)
        {
            const int y = rc.y + rc.height / 2;
            dc.DrawLine(rc.x, y, rc.GetRight() + 1, y);
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(wxBrush(hot ? pal.accentBlue : pal.textSecondary));
            dc.DrawRoundedRectangle(rc.x + rc.width / 2 - FromDIP(18), y - 1, FromDIP(36), 3, 1.5);
        }
        else
        {
            const int x = rc.x + rc.width / 2;
            dc.DrawLine(x, rc.y, x, rc.GetBottom() + 1);
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(wxBrush(hot ? pal.accentBlue : pal.textSecondary));
            dc.DrawRoundedRectangle(x - 1, rc.y + rc.height / 2 - FromDIP(18), 3, FromDIP(36), 1.5);
        }
    };

    drawSash(m_sashRect1, m_draggingSash == DragSash::Sash1 || m_hoverSash == DragSash::Sash1);
    drawSash(m_sashRect2, m_draggingSash == DragSash::Sash2 || m_hoverSash == DragSash::Sash2);
}

void LIXTEEN_WORKSPACE_STAGE::onLeftDown(wxMouseEvent& aEvt)
{
    const DragSash hit = hitTestSash(aEvt.GetPosition());
    if (hit != DragSash::None)
    {
        m_draggingSash = hit;
        if (!HasCapture())
        {
            CaptureMouse();
        }
        Refresh();
    }
}

void LIXTEEN_WORKSPACE_STAGE::onLeftUp(wxMouseEvent&)
{
    if (m_draggingSash != DragSash::None)
    {
        m_draggingSash = DragSash::None;
        if (HasCapture())
        {
            ReleaseMouse();
        }
        Refresh();
    }
}

void LIXTEEN_WORKSPACE_STAGE::onCaptureLost(wxMouseCaptureLostEvent&)
{
    m_draggingSash = DragSash::None;
    Refresh();
}

void LIXTEEN_WORKSPACE_STAGE::onLeave(wxMouseEvent&)
{
    if (m_hoverSash != DragSash::None)
    {
        m_hoverSash = DragSash::None;
        SetCursor(wxNullCursor);
        Refresh();
    }
}

void LIXTEEN_WORKSPACE_STAGE::onMotion(wxMouseEvent& aEvt)
{
    const wxSize sz = GetClientSize();
    if (m_draggingSash != DragSash::None && sz.x > 0 && sz.y > 0)
    {
        if (m_splitMode == WorkbenchSplitMode::SchPcbVertical)
        {
            m_ratioV = std::clamp(static_cast<double>(aEvt.GetPosition().y) / sz.y, 0.22, 0.78);
        }
        else if (m_splitMode == WorkbenchSplitMode::TripleSchSchPcb)
        {
            const double rx = static_cast<double>(aEvt.GetPosition().x) / sz.x;
            if (m_draggingSash == DragSash::Sash1)
            {
                m_tripleRatio1 = std::clamp(rx, 0.20, m_tripleRatio2 - 0.20);
            }
            else
            {
                m_tripleRatio2 = std::clamp(rx, m_tripleRatio1 + 0.20, 0.80);
            }
        }
        else
        {
            m_ratioH = std::clamp(static_cast<double>(aEvt.GetPosition().x) / sz.x, 0.22, 0.78);
        }
        SyncChildBounds();
        Update();
        return;
    }

    const DragSash hit = hitTestSash(aEvt.GetPosition());
    if (hit != m_hoverSash)
    {
        m_hoverSash = hit;
        Refresh();
    }
}

void LIXTEEN_WORKSPACE_STAGE::onPcbHeaderPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(m_pcbHeaderBar);
    const wxSize          sz = m_pcbHeaderBar->GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }
    const MacThemePalette pal = GetMacPalette(m_darkTheme);
    dc.SetBackground(wxBrush(pal.subBarBg));
    dc.Clear();

    dc.SetPen(wxPen(pal.hairline, 1));
    dc.DrawLine(0, sz.y - 1, sz.x, sz.y - 1);

    // Emerald live dot + bold title
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(pal.accentGreen));
    dc.DrawEllipse(FromDIP(10), (sz.y - FromDIP(7)) / 2, FromDIP(7), FromDIP(7));

    wxFont font = m_pcbHeaderBar->GetFont();
    font.SetWeight(wxFONTWEIGHT_BOLD);
    dc.SetFont(font);
    dc.SetTextForeground(pal.textPrimary);
    const int titleX = FromDIP(22);
    int rightLimit = sz.x - FromDIP(10);
    if (m_pcbPropBtn && m_pcbPropBtn->IsShown())
    {
        rightLimit = std::min(rightLimit, m_pcbPropBtn->GetPosition().x - FromDIP(8));
    }
    else if (m_pcbFocusBtn && m_pcbFocusBtn->IsShown())
    {
        rightLimit = std::min(rightLimit, m_pcbFocusBtn->GetPosition().x - FromDIP(8));
    }
    const int maxTitleW = std::max(FromDIP(40), rightLimit - titleX);
    const wxString drawTitle = wxControl::Ellipsize(m_pcbTitle, dc, wxELLIPSIZE_END, maxTitleW);
    int tw = 0;
    int th = 0;
    dc.GetTextExtent(drawTitle, &tw, &th);
    dc.DrawText(drawTitle, titleX, (sz.y - th) / 2);
}

}  // namespace lixteen::wb
