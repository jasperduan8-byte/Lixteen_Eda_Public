#pragma once

#include "lixteen/util/str.h"

#include <wx/brush.h>
#include <wx/colour.h>
#include <wx/font.h>
#include <wx/graphics.h>
#include <wx/pen.h>
#include <wx/string.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

namespace lixteen::wb::preview_detail
{

inline std::string LowerAscii(std::string_view aText)
{
    return lixteen::util::ToLowerAscii(aText);
}

inline std::string FormatMm(double v)
{
    char buf[32]{};
    if (std::abs(v - std::round(v)) < 0.01)
        std::snprintf(buf, sizeof(buf), "%.0f", v);
    else if (std::abs(v * 10.0 - std::round(v * 10.0)) < 0.05)
        std::snprintf(buf, sizeof(buf), "%.1f", v);
    else
        std::snprintf(buf, sizeof(buf), "%.2f", v);
    return std::string(buf);
}

inline void DrawPillBadge(wxGraphicsContext& aGc,
                          const wxFont&      aFont,
                          const wxString&    aText,
                          double             aX,
                          double             aY,
                          double             aHeight,
                          const wxColour&    aFill,
                          const wxColour&    aBorder,
                          const wxColour&    aTextFg,
                          double             aPadX     = 7.0,
                          double*            aOutWidth = nullptr)
{
    aGc.SetFont(aFont, aTextFg);
    double tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
    aGc.GetTextExtent(aText, &tw, &th, &td, &te);
    const double w = tw + aPadX * 2.0;
    aGc.SetBrush(wxBrush(aFill));
    aGc.SetPen(aBorder.IsOk() ? wxPen(aBorder, 1.0) : *wxTRANSPARENT_PEN);
    aGc.DrawRoundedRectangle(aX, aY, w, aHeight, aHeight * 0.5);
    aGc.DrawText(aText, aX + aPadX, aY + (aHeight - th) * 0.5);
    if (aOutWidth) *aOutWidth = w;
}

}  // namespace lixteen::wb::preview_detail
