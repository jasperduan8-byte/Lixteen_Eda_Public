#include "kicad_wb/widgets/mac_widgets_internal.h"

namespace lixteen::wb
{
using namespace mac_widgets_detail;

void DrawMacChevronDown(wxGraphicsContext& aGc,
                        double aCx,
                        double aCy,
                        double aHalfW,
                        const wxColour& aColor,
                        double aStrokePx)
{
    aGc.SetPen(aGc.CreatePen(
        wxGraphicsPenInfo(aColor, aStrokePx).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
    aGc.SetBrush(*wxTRANSPARENT_BRUSH);
    const double h = aHalfW * 0.56;
    StrokePts(aGc, {
        {aCx - aHalfW, aCy - h * 0.5},
        {aCx, aCy + h * 0.75},
        {aCx + aHalfW, aCy - h * 0.5},
    });
}

void DrawMacVectorIcon(wxGraphicsContext& aGc,
                       MacIconId aIcon,
                       double aX,
                       double aY,
                       double aSize,
                       const wxColour& aColor,
                       double aStrokePx)
{
    if (aIcon == MacIconId::None || aSize <= 2.0)
    {
        return;
    }

    aGc.PushState();
    aGc.Translate(aX, aY);
    const double scale = aSize / 24.0;
    aGc.Scale(scale, scale);

    const double w24 = std::clamp(aStrokePx / scale, 1.35, 2.35);

    // Smart Plan B+ Hierarchical Duotone color resolution:
    // - Pure white (e.g. hovered Apple Blue/Red menu pill or PrimaryAccent button): crisp white + frosted white glass fill.
    // - Neutral ink (idle toolbar/menu/dock): refined neutral skeleton + curated Sequoia Pro Studio semantic accent + luminous soft fill.
    // - Chromatic semantic ink (already colored chip/badge/active tool): preserve vivid accent + soft translucent duotone fill.
    const int  maxC      = std::max({aColor.Red(), aColor.Green(), aColor.Blue()});
    const int  minC      = std::min({aColor.Red(), aColor.Green(), aColor.Blue()});
    const bool isWhite   = (minC >= 242);
    const bool isNeutral = !isWhite && ((maxC - minC) <= 28);
    const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
    const bool               dark = (mode == LIXTEEN_THEME_MODE::DARK);
    const bool               eye  = (mode == LIXTEEN_THEME_MODE::EYECARE);

    auto withAlpha = [](const wxColour& c, unsigned char a) -> wxColour
    {
        return wxColour(c.Red(), c.Green(), c.Blue(), a);
    };

    const wxColour cBlue   = dark ? wxColour(74, 168, 255)  : (eye ? wxColour(14, 112, 219) : wxColour(10, 122, 255));
    const wxColour cTeal   = dark ? wxColour(66, 214, 238)  : (eye ? wxColour(12, 138, 156) : wxColour(0, 154, 182));
    const wxColour cGreen  = dark ? wxColour(52, 214, 114)  : (eye ? wxColour(26, 146, 76)  : wxColour(30, 168, 86));
    const wxColour cAmber  = dark ? wxColour(255, 166, 43)  : (eye ? wxColour(206, 110, 10) : wxColour(226, 122, 12));
    const wxColour cIndigo = dark ? wxColour(168, 138, 255) : (eye ? wxColour(98, 80, 206)  : wxColour(108, 86, 226));
    const wxColour cCoral  = dark ? wxColour(255, 96, 92)   : (eye ? wxColour(212, 64, 68)  : wxColour(229, 72, 77));

    const unsigned char fillA = isWhite ? 62 : (dark ? 58 : 44);
    const unsigned char softA = isWhite ? 42 : (dark ? 38 : 26);

    auto pickAccent = [&](const wxColour& aIdeal) -> wxColour
    {
        if (isWhite)
            return wxColour(255, 255, 255);
        if (isNeutral)
            return aIdeal;
        return aColor;
    };

    const wxColour skelCol = aColor;
    const wxColour skelSoft = withAlpha(aColor, softA);

    auto mkPen = [&](const wxColour& aCol, double aW = -1.0, wxPenStyle aStyle = wxPENSTYLE_SOLID)
    {
        const double w = (aW > 0.0) ? aW : w24;
        return aGc.CreatePen(
            wxGraphicsPenInfo(aCol, w).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND).Style(aStyle));
    };

    const wxGraphicsPen   pen       = mkPen(skelCol, w24);
    const wxGraphicsPen   thinPen   = mkPen(skelCol, w24 * 0.78);
    const wxGraphicsBrush fillBrush = aGc.CreateBrush(wxBrush(skelCol));

    aGc.SetPen(pen);
    aGc.SetBrush(*wxTRANSPARENT_BRUSH);

    auto dotCol = [&](double cx, double cy, double r, const wxColour& col)
    {
        aGc.SetPen(*wxTRANSPARENT_PEN);
        aGc.SetBrush(aGc.CreateBrush(wxBrush(col)));
        aGc.DrawEllipse(cx - r, cy - r, r * 2.0, r * 2.0);
        aGc.SetPen(pen);
        aGc.SetBrush(*wxTRANSPARENT_BRUSH);
    };

    auto ringCol = [&](double cx, double cy, double r, const wxColour& strokeC, const wxColour& fillC)
    {
        aGc.SetBrush(aGc.CreateBrush(wxBrush(fillC)));
        aGc.SetPen(mkPen(strokeC, w24 * 0.96));
        aGc.DrawEllipse(cx - r, cy - r, r * 2.0, r * 2.0);
        aGc.SetPen(pen);
        aGc.SetBrush(*wxTRANSPARENT_BRUSH);
    };

    auto fillPoly = [&](std::initializer_list<std::pair<double, double>> pts, const wxColour& fillC)
    {
        wxGraphicsPath p = aGc.CreatePath();
        bool           first = true;
        for (const auto& pt : pts)
        {
            if (first)
            {
                p.MoveToPoint(pt.first, pt.second);
                first = false;
            }
            else
            {
                p.AddLineToPoint(pt.first, pt.second);
            }
        }
        p.CloseSubpath();
        aGc.SetPen(*wxTRANSPARENT_PEN);
        aGc.SetBrush(aGc.CreateBrush(wxBrush(fillC)));
        aGc.FillPath(p);
        aGc.SetPen(pen);
        aGc.SetBrush(*wxTRANSPARENT_BRUSH);
    };

    auto rbox = [&](double x, double y, double w, double h, double r,
                    const wxColour& strokeC, const wxColour& fillC, double sw = -1.0)
    {
        if (fillC.Alpha() > 0)
            aGc.SetBrush(aGc.CreateBrush(wxBrush(fillC)));
        else
            aGc.SetBrush(*wxTRANSPARENT_BRUSH);

        if (strokeC.Alpha() > 0)
            aGc.SetPen(mkPen(strokeC, sw > 0.0 ? sw : w24));
        else
            aGc.SetPen(*wxTRANSPARENT_PEN);

        aGc.DrawRoundedRectangle(x, y, w, h, r);
        aGc.SetPen(pen);
        aGc.SetBrush(*wxTRANSPARENT_BRUSH);
    };

    switch (aIcon)
    {
        case MacIconId::SidebarLeft:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(3.0, 4.0, 6.2, 16.0, 2.0, wxColour(0, 0, 0, 0), withAlpha(acc, fillA), 0.1);
            rbox(3.0, 4.0, 18.0, 16.0, 2.5, skelCol, wxColour(0, 0, 0, 0));
            aGc.StrokeLine(9.2, 4.0, 9.2, 20.0);
            aGc.SetPen(mkPen(acc, w24 * 0.9));
            aGc.StrokeLine(5.4, 8.6, 7.0, 8.6);
            aGc.StrokeLine(5.4, 12.0, 7.0, 12.0);
            break;
        }

        case MacIconId::SidebarRight:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(14.8, 4.0, 6.2, 16.0, 2.0, wxColour(0, 0, 0, 0), withAlpha(acc, fillA), 0.1);
            rbox(3.0, 4.0, 18.0, 16.0, 2.5, skelCol, wxColour(0, 0, 0, 0));
            aGc.StrokeLine(14.8, 4.0, 14.8, 20.0);
            aGc.SetPen(mkPen(acc, w24 * 0.9));
            aGc.StrokeLine(17.0, 8.6, 18.6, 8.6);
            aGc.StrokeLine(17.0, 12.0, 18.6, 12.0);
            break;
        }

        case MacIconId::SidebarBottom:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(3.0, 14.4, 18.0, 5.6, 1.8, wxColour(0, 0, 0, 0), withAlpha(acc, fillA), 0.1);
            rbox(3.0, 4.0, 18.0, 16.0, 2.5, skelCol, wxColour(0, 0, 0, 0));
            aGc.StrokeLine(3.0, 14.4, 21.0, 14.4);
            break;
        }

        case MacIconId::NewProject:
        {
            const wxColour acc = pickAccent(cBlue);
            fillPoly({{5.6, 3.4}, {14.2, 3.4}, {18.4, 7.6}, {18.4, 20.6}, {5.6, 20.6}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{5.6, 3.4}, {14.2, 3.4}, {18.4, 7.6}, {18.4, 20.6}, {5.6, 20.6}, {5.6, 3.4}});
            StrokePts(aGc, {{14.2, 3.4}, {14.2, 7.6}, {18.4, 7.6}});
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(12.0, 11.2, 12.0, 16.8);
            aGc.StrokeLine(9.2, 14.0, 14.8, 14.0);
            break;
        }

        case MacIconId::OpenFolder:
        {
            const wxColour acc = pickAccent(cBlue);
            fillPoly({{3.2, 6.2}, {9.8, 6.2}, {11.8, 8.4}, {20.8, 8.4}, {20.8, 18.8}, {3.2, 18.8}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{3.2, 6.2}, {9.8, 6.2}, {11.8, 8.4}, {20.8, 8.4}, {20.8, 18.8}, {3.2, 18.8}, {3.2, 6.2}});
            aGc.SetPen(mkPen(acc, w24 * 0.92));
            aGc.StrokeLine(4.2, 11.6, 19.8, 11.6);
            break;
        }

        case MacIconId::SmartImport:
        {
            const wxColour acc = pickAccent(cBlue);
            StrokePts(aGc, {{4.0, 14.6}, {4.0, 19.2}, {20.0, 19.2}, {20.0, 14.6}});
            aGc.SetPen(mkPen(acc, w24 * 1.05));
            aGc.StrokeLine(12.0, 3.8, 12.0, 14.6);
            StrokePts(aGc, {{8.2, 10.8}, {12.0, 14.8}, {15.8, 10.8}});
            break;
        }

        case MacIconId::Save:
        {
            const wxColour acc = pickAccent(cGreen);
            fillPoly({{4.0, 4.0}, {16.4, 4.0}, {20.0, 7.6}, {20.0, 20.0}, {4.0, 20.0}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{4.0, 4.0}, {16.4, 4.0}, {20.0, 7.6}, {20.0, 20.0}, {4.0, 20.0}, {4.0, 4.0}});
            StrokePts(aGc, {{7.6, 4.0}, {7.6, 9.0}, {15.4, 9.0}, {15.4, 4.0}});
            rbox(7.4, 13.0, 9.2, 7.0, 1.2, acc, withAlpha(acc, fillA), w24 * 0.92);
            break;
        }

        case MacIconId::HomeWelcome:
        {
            const wxColour acc = pickAccent(cBlue);
            fillPoly({{5.4, 9.8}, {12.0, 4.0}, {18.6, 9.8}, {18.6, 20.0}, {5.4, 20.0}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{3.4, 10.6}, {12.0, 3.6}, {20.6, 10.6}});
            StrokePts(aGc, {{5.4, 9.6}, {5.4, 20.0}, {18.6, 20.0}, {18.6, 9.6}});
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{9.6, 20.0}, {9.6, 14.0}, {14.4, 14.0}, {14.4, 20.0}});
            break;
        }

        case MacIconId::Schematic:
        {
            const wxColour acc = pickAccent(cBlue);
            fillPoly({{7.0, 4.8}, {17.6, 12.0}, {7.0, 19.2}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{7.0, 4.8}, {17.6, 12.0}, {7.0, 19.2}, {7.0, 4.8}});
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(3.0, 8.8, 6.8, 8.8);
            aGc.StrokeLine(3.0, 15.2, 6.8, 15.2);
            aGc.StrokeLine(17.8, 12.0, 21.0, 12.0);
            break;
        }

        case MacIconId::PcbBoard:
        {
            const wxColour acc = pickAccent(cGreen);
            const wxColour viaC = isWhite ? *wxWHITE : (isNeutral ? cAmber : aColor);
            rbox(3.4, 4.4, 17.2, 15.2, 2.6, skelCol, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{7.2, 14.8}, {10.6, 14.8}, {13.4, 9.2}, {16.8, 9.2}});
            dotCol(7.2, 14.8, 1.85, acc);
            dotCol(16.8, 9.2, 1.85, acc);
            dotCol(7.6, 8.8, 1.5, viaC);
            break;
        }

        case MacIconId::DocumentSheet:
        {
            const wxColour acc = pickAccent(cBlue);
            fillPoly({{5.8, 3.5}, {14.4, 3.5}, {18.5, 7.6}, {18.5, 20.5}, {5.8, 20.5}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{5.8, 3.5}, {14.4, 3.5}, {18.5, 7.6}, {18.5, 20.5}, {5.8, 20.5}, {5.8, 3.5}});
            StrokePts(aGc, {{14.4, 3.5}, {14.4, 7.6}, {18.5, 7.6}});
            aGc.SetPen(mkPen(acc, w24 * 0.92));
            aGc.StrokeLine(8.8, 12.4, 15.6, 12.4);
            aGc.StrokeLine(8.8, 16.0, 13.6, 16.0);
            break;
        }

        case MacIconId::PlaceComponent:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(6.6, 6.6, 10.8, 10.8, 2.2, skelCol, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24));
            for (double y : {9.6, 14.4})
            {
                aGc.StrokeLine(3.0, y, 6.4, y);
                aGc.StrokeLine(17.6, y, 21.0, y);
            }
            for (double x : {9.6, 14.4})
            {
                aGc.StrokeLine(x, 3.0, x, 6.4);
                aGc.StrokeLine(x, 17.6, x, 21.0);
            }
            dotCol(9.6, 9.6, 1.25, acc);
            break;
        }

        case MacIconId::DrawWire:
        {
            const wxColour acc = pickAccent(cGreen);
            aGc.SetPen(mkPen(acc, w24 * 1.05));
            StrokePts(aGc, {{5.2, 18.0}, {12.0, 18.0}, {12.0, 6.0}, {18.8, 6.0}});
            ringCol(4.8, 18.0, 2.2, skelCol, withAlpha(acc, fillA));
            ringCol(19.2, 6.0, 2.2, acc, withAlpha(acc, fillA));
            break;
        }

        case MacIconId::NetLabel:
        {
            const wxColour acc = pickAccent(cTeal);
            fillPoly({{4.0, 7.4}, {14.8, 7.4}, {20.2, 12.0}, {14.8, 16.6}, {4.0, 16.6}}, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{4.0, 7.4}, {14.8, 7.4}, {20.2, 12.0}, {14.8, 16.6}, {4.0, 16.6}, {4.0, 7.4}});
            aGc.SetPen(thinPen);
            aGc.StrokeLine(7.8, 12.0, 13.4, 12.0);
            dotCol(4.0, 12.0, 1.75, skelCol);
            break;
        }

        case MacIconId::PowerPort:
        {
            const wxColour acc = pickAccent(cAmber);
            dotCol(12.0, 6.4, 3.4, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24 * 1.05));
            aGc.StrokeLine(5.8, 7.4, 18.2, 7.4);
            aGc.StrokeLine(12.0, 7.4, 12.0, 18.8);
            ringCol(12.0, 19.2, 1.85, skelCol, withAlpha(acc, fillA));
            break;
        }

        case MacIconId::Annotate:
        {
            const wxColour acc = pickAccent(cAmber);
            aGc.StrokeLine(9.8, 4.5, 7.8, 19.5);
            aGc.StrokeLine(16.2, 4.5, 14.2, 19.5);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(5.2, 9.0, 18.8, 9.0);
            aGc.StrokeLine(4.8, 15.0, 18.4, 15.0);
            break;
        }

        case MacIconId::RouteTrack:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.08));
            StrokePts(aGc, {{6.6, 17.4}, {11.2, 17.4}, {15.2, 13.4}, {15.2, 8.6}});
            ringCol(5.2, 17.4, 2.45, skelCol, withAlpha(acc, fillA));
            dotCol(5.2, 17.4, 1.0, acc);
            ringCol(16.6, 6.6, 2.45, acc, withAlpha(acc, fillA));
            dotCol(16.6, 6.6, 1.0, acc);
            break;
        }

        case MacIconId::PlaceVia:
        {
            const wxColour acc   = pickAccent(cAmber);
            const wxColour stubC = isWhite ? *wxWHITE : (isNeutral ? cBlue : aColor);
            aGc.SetPen(mkPen(stubC, w24));
            aGc.StrokeLine(2.8, 12.0, 6.2, 12.0);
            aGc.StrokeLine(17.8, 12.0, 21.2, 12.0);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(mkPen(acc, w24 * 1.18));
            aGc.DrawEllipse(6.2, 6.2, 11.6, 11.6);
            aGc.SetBrush(*wxTRANSPARENT_BRUSH);
            aGc.SetPen(pen);
            aGc.DrawEllipse(9.8, 9.8, 4.4, 4.4);
            break;
        }

        case MacIconId::CopperZone:
        {
            const wxColour acc = pickAccent(cAmber);
            fillPoly({{4.2, 4.6}, {15.6, 4.6}, {19.8, 8.8}, {19.8, 19.4}, {4.2, 19.4}}, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24 * 0.8));
            aGc.StrokeLine(6.8, 16.6, 16.6, 6.8);
            aGc.StrokeLine(6.8, 11.8, 11.8, 6.8);
            aGc.StrokeLine(11.8, 16.6, 16.8, 11.6);
            aGc.SetPen(pen);
            StrokePts(aGc, {{4.2, 4.6}, {15.6, 4.6}, {19.8, 8.8}, {19.8, 19.4}, {4.2, 19.4}, {4.2, 4.6}});
            dotCol(4.2, 4.6, 1.4, acc);
            dotCol(19.8, 8.8, 1.4, acc);
            dotCol(19.8, 19.4, 1.4, acc);
            dotCol(4.2, 19.4, 1.4, acc);
            break;
        }

        case MacIconId::FillZone:
        {
            const wxColour acc = pickAccent(cAmber);
            const wxColour okC = isWhite ? *wxWHITE : (isNeutral ? cGreen : aColor);
            rbox(4.0, 4.0, 14.0, 14.0, 2.2, skelCol, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24 * 0.82));
            aGc.StrokeLine(6.6, 14.8, 14.8, 6.6);
            aGc.StrokeLine(6.6, 10.4, 10.4, 6.6);
            dotCol(16.8, 16.8, 4.2, okC);
            aGc.SetPen(mkPen(isWhite ? wxColour(0, 110, 235) : *wxWHITE, w24 * 0.92));
            StrokePts(aGc, {{14.9, 16.9}, {16.3, 18.3}, {18.9, 15.2}});
            break;
        }

        case MacIconId::View3D:
        {
            const wxColour acc = pickAccent(cGreen);
            fillPoly({{12.0, 3.2}, {19.8, 7.6}, {12.0, 12.0}, {4.2, 7.6}}, withAlpha(acc, fillA));
            fillPoly({{4.2, 7.6}, {12.0, 12.0}, {12.0, 20.8}, {4.2, 16.4}}, skelSoft);
            StrokePts(aGc, {{12.0, 3.2}, {19.8, 7.6}, {19.8, 16.4}, {12.0, 20.8}, {4.2, 16.4}, {4.2, 7.6}, {12.0, 3.2}});
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{4.2, 7.6}, {12.0, 12.0}, {19.8, 7.6}});
            aGc.StrokeLine(12.0, 12.0, 12.0, 20.8);
            break;
        }

        case MacIconId::DesignRules:
        {
            const wxColour c1 = pickAccent(cBlue);
            const wxColour c2 = isWhite ? *wxWHITE : (isNeutral ? cTeal : aColor);
            const wxColour c3 = isWhite ? *wxWHITE : (isNeutral ? cAmber : aColor);
            aGc.StrokeLine(4.4, 7.0, 19.6, 7.0);
            aGc.StrokeLine(4.4, 12.0, 19.6, 12.0);
            aGc.StrokeLine(4.4, 17.0, 19.6, 17.0);
            ringCol(9.0, 7.0, 2.05, c1, withAlpha(c1, fillA));
            ringCol(15.5, 12.0, 2.05, c2, withAlpha(c2, fillA));
            ringCol(8.2, 17.0, 2.05, c3, withAlpha(c3, fillA));
            break;
        }

        case MacIconId::SyncEco:
        {
            const wxColour c1 = pickAccent(cBlue);
            const wxColour c2 = isWhite ? *wxWHITE : (isNeutral ? cTeal : aColor);
            aGc.SetPen(mkPen(c1, w24));
            StrokePts(aGc, {{4.0, 8.6}, {19.2, 8.6}, {15.5, 5.0}});
            aGc.SetPen(mkPen(c2, w24));
            StrokePts(aGc, {{20.0, 15.4}, {4.8, 15.4}, {8.5, 19.0}});
            break;
        }

        case MacIconId::RuleCheck:
        {
            const wxColour acc = pickAccent(cGreen);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(mkPen(acc, w24));
            aGc.DrawEllipse(3.6, 3.6, 16.8, 16.8);
            StrokePts(aGc, {{8.2, 12.2}, {11.0, 15.0}, {16.2, 9.2}});
            break;
        }

        case MacIconId::AiSparkles:
        {
            const wxColour c1 = pickAccent(cIndigo);
            const wxColour c2 = isWhite ? *wxWHITE : (isNeutral ? cTeal : aColor);
            wxGraphicsPath star = aGc.CreatePath();
            star.MoveToPoint(10.8, 3.4);
            star.AddQuadCurveToPoint(11.4, 10.2, 18.2, 10.8);
            star.AddQuadCurveToPoint(11.4, 11.4, 10.8, 18.2);
            star.AddQuadCurveToPoint(10.2, 11.4, 3.4, 10.8);
            star.AddQuadCurveToPoint(10.2, 10.2, 10.8, 3.4);
            star.CloseSubpath();
            aGc.SetBrush(aGc.CreateBrush(wxBrush(c1)));
            aGc.SetPen(*wxTRANSPARENT_PEN);
            aGc.FillPath(star);

            wxGraphicsPath mini = aGc.CreatePath();
            mini.MoveToPoint(18.5, 14.8);
            mini.AddQuadCurveToPoint(18.8, 17.6, 21.6, 17.9);
            mini.AddQuadCurveToPoint(18.8, 18.2, 18.5, 21.0);
            mini.AddQuadCurveToPoint(18.2, 18.2, 15.4, 17.9);
            mini.AddQuadCurveToPoint(18.2, 17.6, 18.5, 14.8);
            mini.CloseSubpath();
            aGc.SetBrush(aGc.CreateBrush(wxBrush(c2)));
            aGc.FillPath(mini);
            break;
        }

        case MacIconId::FabPackage:
        {
            const wxColour acc = pickAccent(cAmber);
            fillPoly({{12.0, 3.4}, {20.4, 7.6}, {12.0, 11.6}, {3.6, 7.6}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{3.6, 7.6}, {12.0, 3.4}, {20.4, 7.6}, {20.4, 16.4}, {12.0, 20.6}, {3.6, 16.4}, {3.6, 7.6}});
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{3.6, 7.6}, {12.0, 11.6}, {20.4, 7.6}});
            aGc.StrokeLine(12.0, 11.6, 12.0, 20.6);
            aGc.SetPen(thinPen);
            aGc.StrokeLine(7.6, 5.5, 16.0, 9.5);
            break;
        }

        case MacIconId::CrossProbe:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(mkPen(acc, w24));
            aGc.DrawEllipse(5.8, 5.8, 12.4, 12.4);
            aGc.SetPen(pen);
            aGc.StrokeLine(12.0, 2.5, 12.0, 6.4);
            aGc.StrokeLine(12.0, 17.6, 12.0, 21.5);
            aGc.StrokeLine(2.5, 12.0, 6.4, 12.0);
            aGc.StrokeLine(17.6, 12.0, 21.5, 12.0);
            dotCol(12.0, 12.0, 2.2, acc);
            break;
        }

        case MacIconId::Appearance:
        {
            const wxColour acc = pickAccent(cIndigo);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(pen);
            aGc.DrawEllipse(4.4, 4.4, 15.2, 15.2);
            {
                constexpr double kPi  = 3.14159265358979323846;
                wxGraphicsPath   half = aGc.CreatePath();
                half.MoveToPoint(12.0, 4.4);
                half.AddArc(12.0, 12.0, 7.6, -kPi * 0.5, kPi * 0.5, true);
                half.CloseSubpath();
                aGc.SetPen(*wxTRANSPARENT_PEN);
                aGc.SetBrush(aGc.CreateBrush(wxBrush(acc)));
                aGc.FillPath(half);
            }
            break;
        }

        case MacIconId::Properties:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(4.4, 4.0, 15.2, 16.0, 2.4, skelCol, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(8.0, 8.6, 16.0, 8.6);
            aGc.SetPen(pen);
            aGc.StrokeLine(8.0, 12.2, 16.0, 12.2);
            aGc.StrokeLine(8.0, 15.8, 13.0, 15.8);
            break;
        }

        case MacIconId::QuickGround:
        {
            const wxColour acc = pickAccent(cAmber);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(12.0, 4.0, 12.0, 11.0);
            aGc.StrokeLine(5.0, 11.0, 19.0, 11.0);
            aGc.SetPen(pen);
            aGc.StrokeLine(7.6, 14.6, 16.4, 14.6);
            aGc.StrokeLine(10.0, 18.2, 14.0, 18.2);
            break;
        }

        case MacIconId::QuickPower:
        {
            const wxColour acc = pickAccent(cAmber);
            dotCol(12.0, 5.4, 3.0, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(12.0, 19.5, 12.0, 7.6);
            aGc.StrokeLine(6.0, 7.6, 18.0, 7.6);
            dotCol(12.0, 5.2, 1.55, acc);
            break;
        }

        case MacIconId::QuickPassive:
        {
            const wxColour acc = pickAccent(cTeal);
            aGc.StrokeLine(2.6, 12.0, 6.0, 12.0);
            aGc.StrokeLine(18.0, 12.0, 21.4, 12.0);
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{6.0, 12.0}, {7.5, 7.6}, {10.5, 16.4}, {13.5, 7.6}, {16.5, 16.4}, {18.0, 12.0}});
            break;
        }

        case MacIconId::QuickSemicon:
        {
            const wxColour acc = pickAccent(cBlue);
            fillPoly({{8.0, 6.5}, {8.0, 17.5}, {16.5, 12.0}}, withAlpha(acc, fillA));
            aGc.StrokeLine(3.0, 12.0, 8.0, 12.0);
            aGc.StrokeLine(16.5, 12.0, 21.0, 12.0);
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{8.0, 6.5}, {8.0, 17.5}, {16.5, 12.0}, {8.0, 6.5}});
            aGc.StrokeLine(16.5, 6.5, 16.5, 17.5);
            break;
        }

        case MacIconId::QuickConnector:
        {
            const wxColour acc = pickAccent(cTeal);
            rbox(6.0, 4.4, 12.0, 15.2, 2.4, skelCol, withAlpha(acc, fillA));
            dotCol(10.0, 9.0, 1.5, acc);
            dotCol(10.0, 15.0, 1.5, acc);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(12.5, 9.0, 15.6, 9.0);
            aGc.StrokeLine(12.5, 15.0, 15.6, 15.0);
            break;
        }

        case MacIconId::MosTransistor:
        {
            const wxColour acc = pickAccent(cIndigo);
            aGc.StrokeLine(3.2, 12.0, 8.2, 12.0);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(8.2, 7.0, 8.2, 17.0);
            aGc.StrokeLine(11.2, 6.2, 11.2, 9.2);
            aGc.StrokeLine(11.2, 10.6, 11.2, 13.4);
            aGc.StrokeLine(11.2, 14.8, 11.2, 17.8);
            aGc.SetPen(pen);
            StrokePts(aGc, {{11.2, 7.8}, {17.8, 7.8}, {17.8, 3.8}});
            StrokePts(aGc, {{11.2, 16.2}, {17.8, 16.2}, {17.8, 20.2}});
            aGc.StrokeLine(11.2, 12.0, 17.8, 12.0);
            aGc.StrokeLine(17.8, 12.0, 17.8, 16.2);
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{13.6, 10.6}, {11.4, 12.0}, {13.6, 13.4}});
            break;
        }

        case MacIconId::ChipIc:
        {
            const wxColour acc = pickAccent(cIndigo);
            rbox(6.5, 5.0, 11.0, 14.0, 2.2, skelCol, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24));
            for (double y : {8.0, 12.0, 16.0})
            {
                aGc.StrokeLine(3.2, y, 6.4, y);
                aGc.StrokeLine(17.6, y, 20.8, y);
            }
            dotCol(9.6, 8.2, 1.25, acc);
            break;
        }

        case MacIconId::CursorSelect:
        {
            const wxColour acc = pickAccent(cBlue);
            fillPoly({{6.0, 3.6}, {6.0, 18.0}, {10.0, 14.0}, {13.6, 20.4}, {15.6, 19.2}, {12.0, 13.0}, {17.6, 13.0}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{6.0, 3.6}, {6.0, 18.0}, {10.0, 14.0}, {13.6, 20.4}, {15.6, 19.2}, {12.0, 13.0}, {17.6, 13.0}, {6.0, 3.6}});
            break;
        }

        case MacIconId::DrawBus:
        {
            const wxColour acc = pickAccent(cIndigo);
            aGc.SetPen(mkPen(acc, w24 * 1.15));
            aGc.StrokeLine(4.2, 19.5, 19.5, 4.2);
            aGc.SetPen(mkPen(acc, w24 * 0.72));
            aGc.StrokeLine(7.4, 20.4, 20.4, 7.4);
            aGc.SetPen(pen);
            StrokePts(aGc, {{4.0, 9.0}, {9.0, 9.0}, {11.4, 11.4}});
            dotCol(11.6, 11.6, 1.65, acc);
            break;
        }

        case MacIconId::NoConnect:
        {
            const wxColour acc = pickAccent(cCoral);
            dotCol(12.0, 12.0, 7.2, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24 * 1.05));
            aGc.StrokeLine(6.8, 6.8, 17.2, 17.2);
            aGc.StrokeLine(17.2, 6.8, 6.8, 17.2);
            break;
        }

        case MacIconId::SubSheet:
        {
            const wxColour acc = pickAccent(cIndigo);
            rbox(4.0, 4.4, 14.0, 15.2, 2.2, skelCol, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(18.0, 8.6, 21.0, 8.6);
            aGc.StrokeLine(18.0, 12.0, 21.0, 12.0);
            aGc.StrokeLine(18.0, 15.4, 21.0, 15.4);
            aGc.SetPen(thinPen);
            aGc.StrokeLine(7.4, 9.2, 13.6, 9.2);
            aGc.StrokeLine(7.4, 13.0, 11.6, 13.0);
            break;
        }

        case MacIconId::GraphicShapes:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(4.0, 4.4, 10.6, 10.6, 2.2, skelCol, withAlpha(acc, fillA));
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(isWhite ? *wxWHITE : (isNeutral ? cTeal : aColor), fillA))));
            aGc.SetPen(mkPen(isWhite ? *wxWHITE : (isNeutral ? cTeal : aColor), w24));
            aGc.DrawEllipse(9.4, 9.4, 10.6, 10.6);
            break;
        }

        case MacIconId::TextLabel:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.StrokeLine(5.4, 5.5, 18.6, 5.5);
            aGc.StrokeLine(5.4, 5.5, 5.4, 8.0);
            aGc.StrokeLine(18.6, 5.5, 18.6, 8.0);
            aGc.StrokeLine(12.0, 5.5, 12.0, 19.0);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(8.8, 19.0, 15.2, 19.0);
            break;
        }

        case MacIconId::HighlightNet:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(mkPen(acc, w24));
            aGc.DrawEllipse(6.2, 6.2, 8.4, 8.4);
            aGc.SetPen(pen);
            aGc.StrokeLine(13.4, 13.4, 19.6, 19.6);
            aGc.SetPen(mkPen(acc, w24 * 0.9));
            aGc.StrokeLine(10.4, 2.8, 10.4, 4.6);
            aGc.StrokeLine(2.8, 10.4, 4.6, 10.4);
            aGc.StrokeLine(5.0, 5.0, 6.4, 6.4);
            break;
        }

        case MacIconId::DeleteEraser:
        {
            const wxColour acc = pickAccent(cCoral);
            fillPoly({{8.4, 18.4}, {19.0, 7.8}, {14.6, 3.4}, {4.0, 14.0}}, withAlpha(acc, fillA));
            StrokePts(aGc, {{8.4, 18.4}, {19.0, 7.8}, {14.6, 3.4}, {4.0, 14.0}, {8.4, 18.4}});
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(7.0, 11.0, 11.4, 15.4);
            aGc.StrokeLine(4.0, 20.0, 20.0, 20.0);
            break;
        }

        case MacIconId::SearchSpotlight:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(pen);
            aGc.DrawEllipse(4.2, 4.2, 11.8, 11.8);
            aGc.SetPen(mkPen(skelCol, w24 * 1.15));
            aGc.StrokeLine(14.5, 14.5, 19.8, 19.8);
            dotCol(10.1, 10.1, 1.75, acc);
            break;
        }

        case MacIconId::CommandKey:
        {
            const wxColour acc = pickAccent(cIndigo);
            rbox(4.2, 4.2, 5.0, 5.0, 2.2, acc, withAlpha(acc, fillA));
            rbox(14.8, 4.2, 5.0, 5.0, 2.2, acc, withAlpha(acc, fillA));
            rbox(4.2, 14.8, 5.0, 5.0, 2.2, acc, withAlpha(acc, fillA));
            rbox(14.8, 14.8, 5.0, 5.0, 2.2, acc, withAlpha(acc, fillA));
            rbox(9.2, 9.2, 5.6, 5.6, 0.8, skelCol, withAlpha(acc, fillA));
            break;
        }

        case MacIconId::GridUnit:
        {
            const wxColour acc = pickAccent(cTeal);
            dotCol(12.0, 12.0, 3.6, withAlpha(acc, fillA));
            for (int gy = 0; gy < 3; ++gy)
            {
                for (int gx = 0; gx < 3; ++gx)
                {
                    const double px = 6.2 + gx * 5.8;
                    const double py = 6.2 + gy * 5.8;
                    if (gx == 1 && gy == 1)
                        dotCol(px, py, 2.05, acc);
                    else
                        dotCol(px, py, 1.35, skelCol);
                }
            }
            break;
        }

        case MacIconId::ZoomFit:
        {
            const wxColour acc = pickAccent(cBlue);
            StrokePts(aGc, {{4.4, 8.6}, {4.4, 4.4}, {8.6, 4.4}});
            StrokePts(aGc, {{15.4, 4.4}, {19.6, 4.4}, {19.6, 8.6}});
            StrokePts(aGc, {{4.4, 15.4}, {4.4, 19.6}, {8.6, 19.6}});
            StrokePts(aGc, {{15.4, 19.6}, {19.6, 19.6}, {19.6, 15.4}});
            rbox(8.2, 8.2, 7.6, 7.6, 1.8, acc, withAlpha(acc, fillA));
            break;
        }

        case MacIconId::LayersStack:
        {
            const wxColour c1 = pickAccent(cBlue);
            const wxColour c2 = isWhite ? *wxWHITE : (isNeutral ? cTeal : aColor);
            const wxColour c3 = isWhite ? *wxWHITE : (isNeutral ? cAmber : aColor);
            fillPoly({{12.0, 3.8}, {20.0, 7.9}, {12.0, 12.0}, {4.0, 7.9}}, withAlpha(c1, fillA));
            aGc.SetPen(mkPen(c1, w24));
            StrokePts(aGc, {{12.0, 3.8}, {20.0, 7.9}, {12.0, 12.0}, {4.0, 7.9}, {12.0, 3.8}});
            aGc.SetPen(mkPen(c2, w24));
            StrokePts(aGc, {{4.0, 12.2}, {12.0, 16.3}, {20.0, 12.2}});
            aGc.SetPen(mkPen(c3, w24));
            StrokePts(aGc, {{4.0, 16.4}, {12.0, 20.5}, {20.0, 16.4}});
            break;
        }

        case MacIconId::DiffPair:
        {
            const wxColour c1 = pickAccent(cBlue);
            const wxColour c2 = isWhite ? *wxWHITE : (isNeutral ? cTeal : aColor);
            aGc.SetPen(mkPen(c1, w24));
            StrokePts(aGc, {{3.8, 13.6}, {8.4, 13.6}, {14.0, 7.6}, {20.0, 7.6}});
            aGc.SetPen(mkPen(c2, w24));
            StrokePts(aGc, {{3.8, 17.8}, {10.0, 17.8}, {15.6, 11.8}, {20.0, 11.8}});
            dotCol(4.0, 13.6, 1.45, c1);
            dotCol(19.8, 7.6, 1.45, c1);
            dotCol(4.0, 17.8, 1.45, c2);
            dotCol(19.8, 11.8, 1.45, c2);
            aGc.SetPen(thinPen);
            aGc.StrokeLine(5.8, 6.8, 9.6, 6.8);
            aGc.StrokeLine(7.7, 4.9, 7.7, 8.7);
            break;
        }

        case MacIconId::FilterFunnel:
        {
            const wxColour acc = pickAccent(cTeal);
            fillPoly({{4.0, 5.0}, {20.0, 5.0}, {14.0, 12.2}, {14.0, 19.0}, {10.0, 17.2}, {10.0, 12.2}}, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24));
            StrokePts(aGc, {{4.0, 5.0}, {20.0, 5.0}, {14.0, 12.2}, {14.0, 19.0}, {10.0, 17.2}, {10.0, 12.2}, {4.0, 5.0}});
            break;
        }

        case MacIconId::SettingsGear:
        {
            const wxColour acc = pickAccent(cBlue);
            for (int t = 0; t < 8; ++t)
            {
                const double ang = static_cast<double>(t) * 0.7853981633974483;
                const double cs  = std::cos(ang);
                const double sn  = std::sin(ang);
                aGc.StrokeLine(12.0 + 5.6 * cs, 12.0 + 5.6 * sn,
                               12.0 + 8.6 * cs, 12.0 + 8.6 * sn);
            }
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.DrawEllipse(6.4, 6.4, 11.2, 11.2);
            ringCol(12.0, 12.0, 2.5, acc, withAlpha(acc, fillA));
            break;
        }

        case MacIconId::SplitScreen:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(12.0, 4.5, 8.5, 15.0, 1.8, wxColour(0, 0, 0, 0), withAlpha(acc, fillA), 0.1);
            rbox(3.5, 4.5, 17.0, 15.0, 2.4, skelCol, wxColour(0, 0, 0, 0));
            aGc.StrokeLine(12.0, 4.8, 12.0, 19.2);
            aGc.SetPen(thinPen);
            aGc.StrokeLine(5.8, 9.0, 9.8, 9.0);
            aGc.StrokeLine(5.8, 12.6, 9.8, 12.6);
            aGc.SetPen(mkPen(acc, w24 * 0.85));
            aGc.StrokeLine(14.2, 11.0, 18.2, 11.0);
            aGc.StrokeLine(16.2, 9.0, 16.2, 13.0);
            break;
        }

        case MacIconId::MeasureRuler:
        {
            const wxColour acc = pickAccent(cIndigo);
            rbox(3.5, 7.2, 17.0, 9.6, 1.8, skelCol, withAlpha(acc, fillA));
            aGc.SetPen(mkPen(acc, w24 * 0.9));
            aGc.StrokeLine(7.0, 7.4, 7.0, 11.4);
            aGc.StrokeLine(10.3, 7.4, 10.3, 12.8);
            aGc.StrokeLine(13.6, 7.4, 13.6, 11.4);
            aGc.StrokeLine(17.0, 7.4, 17.0, 12.8);
            break;
        }

        case MacIconId::FlipBoard:
        {
            const wxColour acc = pickAccent(cIndigo);
            rbox(3.6, 7.6, 6.2, 11.6, 1.8, acc, withAlpha(acc, fillA));
            rbox(14.2, 7.6, 6.2, 11.6, 1.8, skelCol, skelSoft);
            aGc.SetPen(mkPen(acc, w24 * 0.82, wxPENSTYLE_SHORT_DASH));
            aGc.StrokeLine(12.0, 5.2, 12.0, 20.6);
            aGc.SetPen(mkPen(acc, w24 * 0.92));
            {
                wxGraphicsPath flipArc = aGc.CreatePath();
                flipArc.MoveToPoint(7.6, 5.0);
                flipArc.AddQuadCurveToPoint(12.0, 2.4, 16.4, 5.0);
                aGc.StrokePath(flipArc);
            }
            StrokePts(aGc, {{14.4, 3.5}, {16.6, 5.2}, {14.2, 6.2}});
            break;
        }

        case MacIconId::HighContrast:
        {
            const wxColour acc = pickAccent(cIndigo);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(pen);
            aGc.DrawEllipse(4.2, 4.2, 15.6, 15.6);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(acc)));
            aGc.SetPen(*wxTRANSPARENT_PEN);
            aGc.DrawEllipse(8.8, 8.8, 6.4, 6.4);
            break;
        }

        case MacIconId::Ratsnest:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 0.85));
            aGc.StrokeLine(7.4, 6.8, 16.6, 7.4);
            aGc.StrokeLine(6.6, 8.2, 11.4, 16.4);
            aGc.StrokeLine(17.2, 8.6, 12.6, 16.4);
            ringCol(6.0, 6.8, 2.0, skelCol, withAlpha(acc, fillA));
            ringCol(17.8, 7.4, 2.0, skelCol, withAlpha(acc, fillA));
            ringCol(12.0, 17.2, 2.0, acc, withAlpha(acc, fillA));
            break;
        }

        case MacIconId::PartsDb:
        {
            const wxColour acc = pickAccent(cIndigo);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(mkPen(acc, w24));
            aGc.DrawEllipse(4.8, 4.0, 14.4, 4.4);
            aGc.SetPen(pen);
            aGc.StrokeLine(4.8, 6.2, 4.8, 17.6);
            aGc.StrokeLine(19.2, 6.2, 19.2, 17.6);
            {
                wxGraphicsPath dbPath = aGc.CreatePath();
                dbPath.MoveToPoint(4.8, 11.6);
                dbPath.AddCurveToPoint(4.8, 14.4, 19.2, 14.4, 19.2, 11.6);
                dbPath.MoveToPoint(4.8, 17.6);
                dbPath.AddCurveToPoint(4.8, 20.4, 19.2, 20.4, 19.2, 17.6);
                aGc.StrokePath(dbPath);
            }
            break;
        }

        case MacIconId::Refresh:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24));
            wxGraphicsPath arcPath = aGc.CreatePath();
            arcPath.AddArc(12.0, 12.0, 6.8, 0.35, 5.55, true);
            aGc.StrokePath(arcPath);
            StrokePts(aGc, {{18.0, 4.4}, {17.5, 8.0}, {13.8, 7.8}});
            break;
        }

        case MacIconId::AlignLeft:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.15));
            aGc.StrokeLine(4.5, 3.8, 4.5, 20.2);
            rbox(7.8, 6.0, 11.5, 4.5, 1.4, skelCol, withAlpha(acc, fillA), w24 * 0.9);
            rbox(7.8, 13.5, 7.8, 4.5, 1.4, skelCol, skelSoft, w24 * 0.9);
            break;
        }

        case MacIconId::AlignCenterH:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(12.0, 3.6, 12.0, 20.4);
            rbox(5.4, 6.2, 13.2, 4.4, 1.4, skelCol, withAlpha(acc, fillA), w24 * 0.9);
            rbox(7.6, 13.4, 8.8, 4.4, 1.4, skelCol, skelSoft, w24 * 0.9);
            break;
        }

        case MacIconId::AlignRight:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.15));
            aGc.StrokeLine(19.5, 3.8, 19.5, 20.2);
            rbox(4.7, 6.0, 11.5, 4.5, 1.4, skelCol, withAlpha(acc, fillA), w24 * 0.9);
            rbox(8.4, 13.5, 7.8, 4.5, 1.4, skelCol, skelSoft, w24 * 0.9);
            break;
        }

        case MacIconId::AlignTop:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.15));
            aGc.StrokeLine(3.8, 4.5, 20.2, 4.5);
            rbox(6.0, 7.8, 4.5, 11.5, 1.4, skelCol, withAlpha(acc, fillA), w24 * 0.9);
            rbox(13.5, 7.8, 4.5, 7.8, 1.4, skelCol, skelSoft, w24 * 0.9);
            break;
        }

        case MacIconId::AlignCenterV:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(3.6, 12.0, 20.4, 12.0);
            rbox(6.2, 5.4, 4.4, 13.2, 1.4, skelCol, withAlpha(acc, fillA), w24 * 0.9);
            rbox(13.4, 7.6, 4.4, 8.8, 1.4, skelCol, skelSoft, w24 * 0.9);
            break;
        }

        case MacIconId::AlignBottom:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.15));
            aGc.StrokeLine(3.8, 19.5, 20.2, 19.5);
            rbox(6.0, 4.7, 4.5, 11.5, 1.4, skelCol, withAlpha(acc, fillA), w24 * 0.9);
            rbox(13.5, 8.4, 4.5, 7.8, 1.4, skelCol, skelSoft, w24 * 0.9);
            break;
        }

        case MacIconId::DistributeH:
        {
            const wxColour acc = pickAccent(cTeal);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(4.2, 4.2, 4.2, 19.8);
            aGc.StrokeLine(19.8, 4.2, 19.8, 19.8);
            rbox(9.5, 6.2, 5.0, 11.6, 1.5, skelCol, withAlpha(acc, fillA), w24 * 0.9);
            break;
        }

        case MacIconId::DistributeV:
        {
            const wxColour acc = pickAccent(cTeal);
            aGc.SetPen(mkPen(acc, w24));
            aGc.StrokeLine(4.2, 4.2, 19.8, 4.2);
            aGc.StrokeLine(4.2, 19.8, 19.8, 19.8);
            rbox(6.2, 9.5, 11.6, 5.0, 1.5, skelCol, withAlpha(acc, fillA), w24 * 0.9);
            break;
        }

        case MacIconId::MoveExact:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, fillA))));
            aGc.SetPen(mkPen(acc, w24));
            aGc.DrawEllipse(6.0, 6.0, 12.0, 12.0);
            aGc.SetPen(pen);
            aGc.StrokeLine(12.0, 2.8, 12.0, 7.2);
            aGc.StrokeLine(12.0, 16.8, 12.0, 21.2);
            aGc.StrokeLine(2.8, 12.0, 7.2, 12.0);
            aGc.StrokeLine(16.8, 12.0, 21.2, 12.0);
            dotCol(12.0, 12.0, 2.0, acc);
            break;
        }

        case MacIconId::ArrayPattern:
        {
            const wxColour acc = pickAccent(cTeal);
            rbox(4.2, 4.2, 6.2, 6.2, 1.5, acc, withAlpha(acc, fillA), w24 * 0.9);
            rbox(13.6, 4.2, 6.2, 6.2, 1.5, skelCol, skelSoft, w24 * 0.9);
            rbox(4.2, 13.6, 6.2, 6.2, 1.5, skelCol, skelSoft, w24 * 0.9);
            rbox(13.6, 13.6, 6.2, 6.2, 1.5, acc, withAlpha(acc, fillA), w24 * 0.9);
            break;
        }

        case MacIconId::PasteSpecial:
        {
            const wxColour acc = pickAccent(cTeal);
            rbox(4.6, 5.2, 12.4, 14.8, 2.3, skelCol, withAlpha(acc, fillA), w24 * 0.92);
            rbox(7.8, 3.2, 6.0, 3.6, 1.3, acc, withAlpha(acc, fillA), w24 * 0.85);
            aGc.SetPen(mkPen(acc, w24 * 0.85));
            aGc.StrokeLine(7.6, 11.2, 13.6, 11.2);
            aGc.StrokeLine(7.6, 14.6, 11.4, 14.6);
            // 4-point sparkle badge
            wxGraphicsPath sp = aGc.CreatePath();
            sp.MoveToPoint(17.8, 13.0);
            sp.AddQuadCurveToPoint(18.7, 16.0, 21.6, 16.8);
            sp.AddQuadCurveToPoint(18.7, 17.6, 17.8, 20.6);
            sp.AddQuadCurveToPoint(16.9, 17.6, 14.0, 16.8);
            sp.AddQuadCurveToPoint(16.9, 16.0, 17.8, 13.0);
            sp.CloseSubpath();
            aGc.SetPen(*wxTRANSPARENT_PEN);
            aGc.SetBrush(aGc.CreateBrush(wxBrush(acc)));
            aGc.FillPath(sp);
            break;
        }

        case MacIconId::SelectMarquee:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 0.95, wxPENSTYLE_SHORT_DASH));
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, softA))));
            aGc.DrawRectangle(4.5, 4.5, 15.0, 15.0);
            break;
        }

        case MacIconId::AdMoveCross:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.0));
            aGc.StrokeLine(12.0, 3.6, 12.0, 20.4);
            aGc.StrokeLine(3.6, 12.0, 20.4, 12.0);
            StrokePts(aGc, {{9.4, 6.4}, {12.0, 3.6}, {14.6, 6.4}});
            StrokePts(aGc, {{9.4, 17.6}, {12.0, 20.4}, {14.6, 17.6}});
            StrokePts(aGc, {{6.4, 9.4}, {3.6, 12.0}, {6.4, 14.6}});
            StrokePts(aGc, {{17.6, 9.4}, {20.4, 12.0}, {17.6, 14.6}});
            break;
        }

        case MacIconId::AdWireWaves:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.15));
            StrokePts(aGc, {{3.4, 8.2}, {9.0, 8.2}, {14.2, 12.4}, {20.6, 12.4}});
            aGc.SetPen(mkPen(isWhite ? *wxWHITE : cTeal, w24 * 1.05));
            StrokePts(aGc, {{3.4, 13.8}, {8.8, 13.8}, {14.0, 18.0}, {20.6, 18.0}});
            break;
        }

        case MacIconId::AdNetLabelTag:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 0.95));
            // Clean "Net" stylized tag over wire underline (AD style)
            aGc.StrokeLine(3.6, 18.8, 20.4, 18.8);
            StrokePts(aGc, {{4.8, 15.6}, {4.8, 7.6}, {9.6, 15.6}, {9.6, 7.6}});
            StrokePts(aGc, {{12.2, 11.8}, {15.6, 11.8}, {15.6, 10.2}, {12.2, 10.2}, {12.2, 15.2}, {15.8, 15.2}});
            aGc.StrokeLine(18.4, 7.6, 18.4, 15.4);
            aGc.StrokeLine(16.8, 10.2, 20.2, 10.2);
            break;
        }

        case MacIconId::AdPowerVcc:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            const wxColour blu = isWhite ? *wxWHITE : cBlue;
            // Mini blue "Vcc" hint above red T-bar (iconic AD Power Port)
            aGc.SetPen(mkPen(blu, w24 * 0.85));
            StrokePts(aGc, {{4.6, 4.2}, {6.6, 9.4}, {8.6, 4.2}});
            StrokePts(aGc, {{13.6, 5.4}, {11.2, 5.4}, {10.6, 7.2}, {11.2, 9.2}, {13.6, 9.2}});
            StrokePts(aGc, {{19.2, 5.4}, {16.8, 5.4}, {16.2, 7.2}, {16.8, 9.2}, {19.2, 9.2}});
            aGc.SetPen(mkPen(red, w24 * 1.15));
            aGc.StrokeLine(4.6, 12.8, 19.4, 12.8);
            aGc.StrokeLine(12.0, 12.8, 12.0, 21.0);
            break;
        }

        case MacIconId::AdPowerBar:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.15));
            aGc.StrokeLine(4.6, 7.0, 19.4, 7.0);
            aGc.StrokeLine(12.0, 7.0, 12.0, 20.4);
            break;
        }

        case MacIconId::AdPowerArrow:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.05));
            StrokePts(aGc, {{12.0, 3.8}, {6.6, 12.4}, {17.4, 12.4}, {12.0, 3.8}});
            aGc.StrokeLine(12.0, 4.4, 12.0, 20.6);
            break;
        }

        case MacIconId::AdPowerWave:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.05));
            aGc.StrokeLine(12.0, 10.6, 12.0, 20.6);
            wxGraphicsPath wp = aGc.CreatePath();
            wp.MoveToPoint(4.2, 13.0);
            wp.AddCurveToPoint(7.2, 7.2, 11.4, 11.4, 14.0, 10.2);
            wp.AddCurveToPoint(16.6, 9.0, 18.4, 8.2, 20.2, 5.2);
            aGc.StrokePath(wp);
            break;
        }

        case MacIconId::AdPowerCircle:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.05));
            aGc.SetBrush(*wxTRANSPARENT_BRUSH);
            aGc.DrawEllipse(7.6, 3.8, 8.8, 8.8);
            aGc.StrokeLine(12.0, 12.6, 12.0, 20.6);
            break;
        }

        case MacIconId::AdPowerGnd:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.05));
            aGc.StrokeLine(12.0, 3.6, 12.0, 11.4);
            aGc.StrokeLine(4.4, 11.4, 19.6, 11.4);
            aGc.StrokeLine(7.2, 15.2, 16.8, 15.2);
            aGc.StrokeLine(9.8, 19.0, 14.2, 19.0);
            break;
        }

        case MacIconId::AdPowerSignalGnd:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.05));
            aGc.StrokeLine(12.0, 3.6, 12.0, 11.4);
            StrokePts(aGc, {{5.6, 11.4}, {18.4, 11.4}, {12.0, 19.8}, {5.6, 11.4}});
            break;
        }

        case MacIconId::AdPowerEarth:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.05));
            aGc.StrokeLine(12.0, 3.8, 12.0, 13.0);
            aGc.StrokeLine(4.6, 13.0, 19.4, 13.0);
            aGc.StrokeLine(7.2, 13.0, 4.4, 19.2);
            aGc.StrokeLine(12.0, 13.0, 9.2, 19.2);
            aGc.StrokeLine(16.8, 13.0, 14.0, 19.2);
            break;
        }

        case MacIconId::AdPortYellow:
        {
            const wxColour acc = isWhite ? *wxWHITE : cAmber;
            fillPoly({{3.6, 6.8}, {15.2, 6.8}, {20.4, 12.0}, {15.2, 17.2}, {3.6, 17.2}}, withAlpha(acc, fillA + 28));
            aGc.SetPen(mkPen(acc, w24 * 1.0));
            StrokePts(aGc, {{3.6, 6.8}, {15.2, 6.8}, {20.4, 12.0}, {15.2, 17.2}, {3.6, 17.2}, {3.6, 6.8}});
            aGc.StrokeLine(7.4, 12.0, 13.6, 12.0);
            break;
        }

        case MacIconId::AdOffSheetConn:
        {
            const wxColour acc = isWhite ? *wxWHITE : cCoral;
            const wxColour blu = isWhite ? *wxWHITE : cBlue;
            aGc.SetPen(mkPen(blu, w24 * 1.0));
            aGc.StrokeLine(3.6, 12.0, 9.6, 12.0);
            aGc.SetPen(mkPen(acc, w24 * 1.1));
            StrokePts(aGc, {{9.6, 6.8}, {14.6, 12.0}, {9.6, 17.2}});
            StrokePts(aGc, {{15.0, 6.8}, {20.0, 12.0}, {15.0, 17.2}});
            break;
        }

        case MacIconId::AdDirectiveParam:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 0.95));
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(red, softA))));
            aGc.StrokeLine(3.2, 12.0, 7.2, 12.0);
            aGc.DrawEllipse(7.2, 5.4, 13.2, 13.2);
            dotCol(13.8, 9.2, 1.15, red);
            aGc.SetPen(mkPen(red, w24 * 1.05));
            aGc.StrokeLine(13.8, 11.4, 13.8, 15.8);
            break;
        }

        case MacIconId::AdDirectiveNoErc:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.3));
            aGc.StrokeLine(5.4, 5.4, 18.6, 18.6);
            aGc.StrokeLine(18.6, 5.4, 5.4, 18.6);
            break;
        }

        case MacIconId::AdDirectiveDiffPair:
        {
            // Authentic AD no-box crimson flared double-wave differential pair emblem
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 1.1));
            StrokePts(aGc, {{3.0, 9.6}, {7.4, 9.6}, {9.8, 6.4}, {14.2, 6.4}, {16.6, 9.6}, {21.0, 9.6}});
            StrokePts(aGc, {{3.0, 14.4}, {7.4, 14.4}, {9.8, 17.6}, {14.2, 17.6}, {16.6, 14.4}, {21.0, 14.4}});
            dotCol(12.0, 12.0, 1.25, red);
            break;
        }

        case MacIconId::AdBlanketArea:
        {
            const wxColour red = isWhite ? *wxWHITE : cCoral;
            aGc.SetPen(mkPen(red, w24 * 0.95, wxPENSTYLE_SHORT_DASH));
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(red, softA))));
            aGc.DrawRectangle(4.2, 4.2, 15.6, 15.6);
            fillPoly({{4.2, 4.2}, {10.4, 4.2}, {4.2, 10.4}}, red);
            break;
        }

        case MacIconId::AdGraphicArc:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.1));
            wxGraphicsPath ap = aGc.CreatePath();
            ap.AddArc(12.0, 14.8, 7.8, 3.14159265, 0.0, true);
            aGc.StrokePath(ap);
            break;
        }

        case MacIconId::AdGraphicCircle:
        {
            const wxColour acc = pickAccent(cAmber);
            aGc.SetPen(mkPen(acc, w24 * 1.0));
            aGc.SetBrush(aGc.CreateBrush(wxBrush(withAlpha(acc, softA))));
            aGc.DrawEllipse(4.6, 4.6, 14.8, 14.8);
            aGc.StrokeLine(12.0, 12.0, 17.2, 6.8);
            break;
        }

        case MacIconId::AdGraphicRect:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(4.4, 5.4, 15.2, 13.2, 1.4, acc, withAlpha(acc, fillA + 20), w24 * 1.0);
            break;
        }

        case MacIconId::AdGraphicLine:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.2));
            aGc.StrokeLine(4.8, 19.2, 19.2, 4.8);
            break;
        }

        case MacIconId::AdGraphicBezier:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.05));
            wxGraphicsPath bp = aGc.CreatePath();
            bp.MoveToPoint(4.8, 18.0);
            bp.AddCurveToPoint(4.8, 5.0, 12.0, 5.0, 12.0, 12.0);
            bp.AddCurveToPoint(12.0, 19.0, 19.2, 19.0, 19.2, 6.0);
            aGc.StrokePath(bp);
            break;
        }

        case MacIconId::AdGraphicImage:
        {
            const wxColour acc = pickAccent(cBlue);
            rbox(3.8, 4.8, 16.4, 14.4, 2.0, acc, withAlpha(acc, softA), w24 * 0.95);
            fillPoly({{5.2, 17.8}, {9.8, 11.4}, {13.0, 14.8}, {15.6, 12.4}, {18.8, 17.8}}, withAlpha(acc, fillA + 36));
            dotCol(15.6, 8.6, 1.5, acc);
            break;
        }

        case MacIconId::AdTextSerifA:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.2));
            StrokePts(aGc, {{5.4, 19.2}, {12.0, 4.4}, {18.6, 19.2}});
            aGc.StrokeLine(7.8, 14.2, 16.2, 14.2);
            aGc.SetPen(mkPen(acc, w24 * 0.95));
            aGc.StrokeLine(3.8, 19.2, 7.6, 19.2);
            aGc.StrokeLine(16.4, 19.2, 20.2, 19.2);
            break;
        }

        case MacIconId::UserAccount:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.15));
            aGc.SetBrush(*wxTRANSPARENT_BRUSH);
            // Head circle
            aGc.DrawEllipse(8.5, 4.2, 7.0, 7.0);
            // Shoulders smooth arc
            wxGraphicsPath p = aGc.CreatePath();
            p.MoveToPoint(4.8, 19.8);
            p.AddCurveToPoint(5.2, 14.6, 18.8, 14.6, 19.2, 19.8);
            aGc.StrokePath(p);
            break;
        }

        case MacIconId::CloudSync:
        {
            const wxColour acc = pickAccent(cBlue);
            aGc.SetPen(mkPen(acc, w24 * 1.1));
            aGc.SetBrush(*wxTRANSPARENT_BRUSH);
            // Clean minimalist cloud silhouette
            wxGraphicsPath c = aGc.CreatePath();
            c.MoveToPoint(6.8, 17.6);
            c.AddLineToPoint(17.2, 17.6);
            c.AddCurveToPoint(20.6, 17.6, 21.0, 12.6, 17.8, 11.8);
            c.AddCurveToPoint(17.6, 7.4, 11.6, 5.8, 9.2, 9.2);
            c.AddCurveToPoint(6.2, 8.8, 3.6, 11.4, 4.0, 14.4);
            c.AddCurveToPoint(4.2, 16.4, 5.4, 17.6, 6.8, 17.6);
            aGc.StrokePath(c);
            // Sync upward arrow inside cloud
            aGc.SetPen(mkPen(acc, w24 * 0.95));
            aGc.StrokeLine(12.0, 15.6, 12.0, 11.2);
            StrokePts(aGc, {{9.8, 13.0}, {12.0, 10.8}, {14.2, 13.0}});
            break;
        }

        case MacIconId::None:
        default:
            break;
    }

    aGc.PopState();
}

MacSearchIcon::MacSearchIcon(wxWindow* aParent, bool aDark, int aIconDip, double aStroke) :
        MacSearchIcon(aParent,
                      aDark ? LIXTEEN_THEME_MODE::DARK : LIXTEEN_THEME_MODE::LIGHT,
                      aIconDip,
                      aStroke)
{
}

MacSearchIcon::MacSearchIcon(wxWindow*          aParent,
                             LIXTEEN_THEME_MODE aMode,
                             int                aIconDip,
                             double             aStroke) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxSize(18, 18), wxNO_BORDER),
        m_mode(aMode),
        m_iconDip(aIconDip),
        m_stroke(aStroke)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(FromDIP(wxSize(18, 18)));
    SetMaxSize(FromDIP(wxSize(18, 18)));
    Bind(wxEVT_PAINT, &MacSearchIcon::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
}

void MacSearchIcon::ApplyTheme(bool aDark)
{
    ApplyMode(aDark ? LIXTEEN_THEME_MODE::DARK : LIXTEEN_THEME_MODE::LIGHT);
}

void MacSearchIcon::ApplyMode(LIXTEEN_THEME_MODE aMode)
{
    m_mode = aMode;
    Refresh();
}

void MacSearchIcon::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const MacThemePalette pal = GetMacPalette(m_mode);
    dc.SetBackground(wxBrush(pal.surfaceBg));
    dc.Clear();
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc)
    {
        return;
    }
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
    const wxSize sz = GetClientSize();
    const double ic = FromDIP(m_iconDip);
    DrawMacVectorIcon(*gc, MacIconId::SearchSpotlight,
                      (sz.x - ic) * 0.5, (sz.y - ic) * 0.5, ic,
                      pal.textSecondary, m_stroke);
}

namespace
{
void InvalidateLixteenDpiSubtree(wxWindow* aWin)
{
    if (!aWin)
    {
        return;
    }
    if (auto* btn = dynamic_cast<MacToolbarButton*>(aWin))
    {
        btn->HandleDpiChanged();
    }
    else if (auto* seg = dynamic_cast<MacSegmentedControl*>(aWin))
    {
        seg->HandleDpiChanged();
    }
    else if (auto* badge = dynamic_cast<MacStatusBadge*>(aWin))
    {
        badge->HandleDpiChanged();
    }
    else if (auto* div = dynamic_cast<MacVerticalDivider*>(aWin))
    {
        div->HandleDpiChanged();
    }
    for (wxWindow* child : aWin->GetChildren())
    {
        InvalidateLixteenDpiSubtree(child);
    }
    aWin->InvalidateBestSize();
}
}  // namespace

void PropagateLixteenDpiChanged(wxWindow* aRoot)
{
    if (!aRoot)
    {
        return;
    }
    aRoot->Freeze();
    InvalidateLixteenDpiSubtree(aRoot);
    aRoot->Layout();
    aRoot->Thaw();
    aRoot->Refresh(false);
}

}  // namespace lixteen::wb
