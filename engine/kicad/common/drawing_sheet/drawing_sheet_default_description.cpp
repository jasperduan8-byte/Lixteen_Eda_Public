/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 1992-2013 Jean-Pierre Charras <jp.charras at wanadoo.fr>.
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

/*
 * keyword used in drawing sheet are listed in drawing_sheet.keywords file
 */

/*
 *  Items use coordinates.
 *  A coordinate is defined relative to a page corner
 *  A coordinate is the X pos, the Y pos, and the corner which is the coordinate origin
 *  the default is the bottom right corner
 *  example: (start 10 0 ltcorner) or (start 20 10)
 *  The direction depends on the corner: a positive coordinate define a point
 *  from the corner origin, to the opposite corner.
 *
 *  Items are defined by a name, coordinates in mm and some attributes,
 *  and can be repeated.
 *  for instance (repeat 2) (incrx 2) (incry 2) repeat the item 2 times,
 *  and coordinates are incremented by 2 on X direction, and 2 on Y direction
 *  Comments are allowed. they are inside (), and start by the keyword comment
 *  example:
 *  (comment rect around the title block)
 *
 *  Lines and rect are defined by 2 coordinates start and end, and attributes.
 *  Attributes are linewidth and repeat parameters.
 *  example:
 *  (line (start 50 2 ltcorner) (end 50 0 ltcorner) (repeat 30) (incrx 50) )
 *  (rect (comment rect around the title block) (linewidth 0.15) (start 110 34) (end 2 2) )
 *
 *  Texts are defined by the text (between quotes), the position, and attributes
 *  example
 *  "(tbtext \"1\" (pos 25 1 lbcorner) (font (size 1.3 1.3)) (repeat 100) (incrx 50) )"
 *  the text can be rotated by (rotation <value>) with value = rot angle in degrees
 *  (font (size 1.3 1.3) bold italic) defines a specific size,
 *    with bold and italic options
 *  (justify <justif keyword>) controls the text justification (the default is left)
 *  justif keyword is center, left, right, top and bottom
 *  (justify center top) is a text centered on X axis and top aligned on vertical axis
 *  The text size can be constrained:
 *  (maxlen <value>) and (maxheight <value>) force the actual text x and/or y size to be
 *  reduced to limit the text height to the maxheight value,
 *  and the full text x size to the maxlen value.
 *  If the actual text size is smaller than limits, its size is not modified.
 *
 * Texts can include a format symbol, a la printf.
 * At run time these format symbols will be replaced by their actual value.
 *
 * format symbols are:
 *
 * %% = replaced by %
 * %K = Kicad version
 * %Z = paper format name (A4, USLetter ...)
 * %Y = company name
 * %D = date
 * %R = revision
 * %S = sheet number
 * %N = number of sheets
 * %Cx = comment (x = 0 to 9 to identify the comment)
 * %F = filename
 * %P = sheet path (sheet full name)
 * %T = title
 *
 * example:
 * (tbtext \"Size: %Z\" ...) displays "Size A4" or Size USLetter"
 *
 *  Poly Polygons
 *  Set of filled polygons are supported.
 *
 *  The main purpose is to allow logos, or complex shapes
 *  They support the repeat and rotation options
 *  They are defined by
 *  (polygon (position ..) <rotation>  <linewidth>
 *  the parameter linewidth defines the pen size used to draw/plot
 *  the polygon outlines (default = 0)
 *  example:
 *  (polygon (pos 134 18 rbcorner) (rotate 20)  (linewidth 0.00254)
 *
 *  and a list of corners like
 *  (pts (xy 20.574 8.382) (xy 19.9009 8.382) (xy 19.9009 6.26364) (xy 19.7485 5.98932)
 *  .... )
 *
 *  each sequence like
 *  (pts (xy 20.574 8.382) (xy 19.9009 8.382) (xy 19.9009 6.26364) (xy 19.7485 5.98932)
 *  .... )
 *  defines a polygon.
 *  Each coordinate is relative to the polygon position.
 *  Therefore a "polygon" is in fact a set of polygons, of a poly polygon
 *
 */


// height of the coordinates band 2.0 mm
// coordinates text size 1.3 mm
// default text size 1.5 mm
// default line width 0.15 mm
// frame ref pitch 50 mm

// Default drawing sheet (Lixteen EDA compact 3-row bottom-right title block, sizes in mm)
extern const char defaultDrawingSheet[] =
    "(kicad_wks (version 20210606) (generator pl_editor)\n"
    "(setup (textsize 1.25 1.25)(linewidth 0.16)(textlinewidth 0.13)\n"
    "(left_margin 7)(right_margin 7)(top_margin 7)(bottom_margin 7))\n"
    "(rect (name \"frame_inner\") (start 0 0 ltcorner) (end 0 0) (linewidth 0.18))\n"
    "(rect (name \"tb_box\") (start 112 18) (end 0 0) (linewidth 0.20))\n"
    "(line (name \"\") (start 112 10.8) (end 0 10.8) (linewidth 0.16))\n"
    "(line (name \"\") (start 112 5.4) (end 0 5.4) (linewidth 0.12))\n"
    "(line (name \"\") (start 38.08 18) (end 38.08 10.8) (linewidth 0.12))\n"
    "(line (name \"\") (start 64.96 10.8) (end 64.96 5.4) (linewidth 0.12))\n"
    "(line (name \"\") (start 49.28 10.8) (end 49.28 5.4) (linewidth 0.12))\n"
    "(line (name \"\") (start 24.64 10.8) (end 24.64 5.4) (linewidth 0.12))\n"
    "(line (name \"\") (start 64.96 5.4) (end 64.96 0) (linewidth 0.12))\n"
    "(line (name \"\") (start 29.12 5.4) (end 29.12 0) (linewidth 0.12))\n"
    "(tbtext \"${TITLE}\" (name \"\") (pos 110.6 13.0) (font (size 1.65 1.65) bold) (maxlen 71.0))\n"
    "(tbtext \"${COMPANY}\" (name \"\") (pos 36.7 13.0) (font (size 1.26 1.26) bold) (maxlen 35.0))\n"
    "(tbtext \"${COMMENT2}\" (name \"\") (pos 110.6 8.1) (font (size 1.12 1.12)) (maxlen 44.0))\n"
    "(tbtext \"${REVISION}\" (name \"\") (pos 63.6 8.1) (font (size 1.12 1.12) bold) (maxlen 13.0))\n"
    "(tbtext \"${COMMENT1}\" (name \"\") (pos 47.9 8.1) (font (size 1.12 1.12)) (maxlen 22.0))\n"
    "(tbtext \"${COMMENT3}\" (name \"\") (pos 23.3 8.1) (font (size 1.12 1.12)) (maxlen 22.0))\n"
    "(tbtext \"${ISSUE_DATE}\" (name \"\") (pos 110.6 2.7) (font (size 1.12 1.12)) (maxlen 44.0))\n"
    "(tbtext \"${COMMENT4}\" (name \"\") (pos 63.6 2.7) (font (size 1.12 1.12)) (maxlen 33.0))\n"
    "(tbtext \"${PAPER} · ${#}/${##}\" (name \"\") (pos 14.56 2.7) (justify center) (font (size 1.12 1.12) bold) (maxlen 27.0))\n"
    ")\n";

extern const char emptyDrawingSheet[] =
    "(kicad_wks (version 20210606) (generator pl_editor)\n"
    "(setup (textsize 1.5 1.5)(linewidth 0.15)(textlinewidth 0.15)\n"
    "(left_margin 10)(right_margin 10)(top_margin 10)(bottom_margin 10))\n"
    "(line (name \"segm1:Line\") (start 0 0) (end 0 0))\n"
    ")\n";
