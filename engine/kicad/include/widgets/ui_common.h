/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * @file ui_common.h
 * Functions to provide common constants and other functions to assist
 * in making a consistent UI
 */

#ifndef UI_COMMON_H
#define UI_COMMON_H

#include <kicommon.h>
#include "report_severity.h"      // enum SEVERITY
#include <wx/checkbox.h>
#include <wx/colour.h>
#include <wx/font.h>
#include <wx/gdicmn.h>
#include <wx/radiobut.h>
#include <wx/string.h>

class wxBitmapBundle;
class wxDC;
class wxSize;
class wxTextCtrl;
class wxTextEntry;
class wxWindow;
class wxMenuItem;
class wxMenu;

/**
 * Used for holding indeterminate values, such as with multiple selections
 * holding different values or controls which do not wish to set a value.
 */
#define INDETERMINATE_STATE _( "-- mixed values --" )
#define INDETERMINATE_ACTION _( "-- leave unchanged --" )

namespace KIUI
{

const int c_IndicatorSizeDIP = 10;


/**
 * Get the standard margin around a widget in the KiCad UI
 * @return margin in pixels
 */
KICOMMON_API int GetStdMargin();

/**
 * Return the size of @a aSingleLine of text when it is rendered in @a aWindow
 * using whatever font is currently set in that window.
 */
KICOMMON_API wxSize GetTextSize( const wxString& aSingleLine, wxWindow* aWindow );

KICOMMON_API wxFont GetMonospacedUIFont();

KICOMMON_API wxFont GetControlFont( wxWindow* aWindow );
KICOMMON_API wxFont GetInfoFont( wxWindow* aWindow );
KICOMMON_API wxFont GetSmallInfoFont( wxWindow* aWindow );
KICOMMON_API wxFont GetDockedPaneFont( wxWindow* aWindow );
KICOMMON_API wxFont GetStatusFont( wxWindow* aWindow );

/**
 * Draw a crisp, theme-aware macOS vector checkbox into \a aDc within \a aRect.
 * @param aState 0 = unchecked, 1 = checked, 2 = indeterminate/partial.
 */
KICOMMON_API void DrawMacCheckboxIcon( wxDC& aDc, const wxRect& aRect, const wxColour& aBgColor,
                                       int aState, bool aHovered = false, bool aDisabled = false );

/**
 * Draw a crisp, theme-aware macOS vector radio button into \a aDc within \a aRect.
 */
KICOMMON_API void DrawMacRadioIcon( wxDC& aDc, const wxRect& aRect, const wxColour& aBgColor,
                                    bool aChecked, bool aHovered = false, bool aDisabled = false );

/**
 * Set the minimum pixel width on a text control in order to make a text
 * string be fully visible within it.
 *
 * The current font within the text control is considered.  The text can come either from
 * the control or be given as an argument.  If the text control is larger than needed, then
 * nothing is done.
 *
 * @param aCtrl the text control to potentially make wider.
 * @param aString the text that is used in sizing the control's pixel width.
 * If NULL, then
 *   the text already within the control is used.
 * @return true if the \a aCtrl had its size changed, else false.
 */
KICOMMON_API bool EnsureTextCtrlWidth( wxTextCtrl* aCtrl, const wxString* aString = nullptr );

/**
 * Select the number (or "?") in a reference for ease of editing.
 */
KICOMMON_API void SelectReferenceNumber( wxTextEntry* aTextEntry );

/**
 * Ellipsize text (at the end) to be no more than 1/3 of the window width.
 *
 * @return shortened text ending with an ellipsis.
 */
KICOMMON_API wxString EllipsizeStatusText( wxWindow* aWindow, const wxString& aString );

/**
 * Ellipsize text (at the end) to be no more than 36 characters.
 *
 * @return shortened text ending with an ellipsis.
 */
KICOMMON_API wxString EllipsizeMenuText( const wxString& aString );

/**
 * Check if a input control has focus.
 *
 * @param aFocus Control that has focus, if null, wxWidgets will be queried
 */
KICOMMON_API bool IsInputControlFocused( wxWindow* aFocus = nullptr );

/**
 * Check if a input control has focus.
 *
 * @param aFocus Control that test if editable
 * @return True if control is input and editable OR control is not a input. False if control is
 *         input and not editable.
 */
KICOMMON_API bool IsInputControlEditable( wxWindow* aControl );

KICOMMON_API bool IsModalDialogFocused();

/**
 * Makes a window read-only.  Does some extra work over wxWindow::Disable() to make sure you
 * can still scroll around in sub-windows.
 */
KICOMMON_API void Disable( wxWindow* aWindow );

KICOMMON_API extern const wxString s_FocusStealableInputName;


/**
 * Add a bitmap to a menuitem.
 *
 * It is added only if use images in menus config option allows it.  For wxITEM_CHECK
 * or wxITEM_RADIO menuitems, the bitmap is added only on Windows, other platforms do
 * not support it
 *
 * @param aMenu is the menuitem.
 * @param aImage is the icon to add to aMenu.
 */
KICOMMON_API void AddBitmapToMenuItem( wxMenuItem* aMenu, const wxBitmapBundle& aImage );


/**
 * Create and insert a menu item with an icon into \a aMenu.
 *
 * @param aMenu is the menu to add the new item.
 * @param aId is the command ID for the new menu item.
 * @param aText is the string for the new menu item.
 * @param aImage is the icon to add to the new menu item.
 * @param aType is the type of menu :wxITEM_NORMAL (default), wxITEM_CHECK ...
 * @return a pointer to the new created wxMenuItem.
 */
KICOMMON_API wxMenuItem* AddMenuItem( wxMenu* aMenu, int aId, const wxString& aText,
                                      const wxBitmapBundle& aImage,
                                      wxItemKind            aType = wxITEM_NORMAL );


/**
 * Create and insert a menu item with an icon and a help message string into \a aMenu.
 *
 * @param aMenu is the menu to add the new item.
 * @param aId is the command ID for the new menu item.
 * @param aText is the string for the new menu item.
 * @param aHelpText is the help message string for the new menu item.
 * @param aImage is the icon to add to the new menu item.
 * @param aType is the type of menu :wxITEM_NORMAL (default), wxITEM_CHECK ...
 * @return a pointer to the new created wxMenuItem.
 */
KICOMMON_API wxMenuItem* AddMenuItem( wxMenu* aMenu, int aId, const wxString& aText,
                                      const wxString& aHelpText, const wxBitmapBundle& aImage,
                                      wxItemKind aType = wxITEM_NORMAL );


/**
 * Create and insert a menu item with an icon into \a aSubMenu in \a aMenu.
 *
 * @param aMenu is the menu to add the new submenu item.
 * @param aSubMenu is the submenu to add the new menu.
 * @param aId is the command ID for the new menu item.
 * @param aText is the string for the new menu item.
 * @param aImage is the icon to add to the new menu item.
 * @return a pointer to the new created wxMenuItem,
 */
KICOMMON_API wxMenuItem* AddMenuItem( wxMenu* aMenu, wxMenu* aSubMenu, int aId,
                                      const wxString& aText, const wxBitmapBundle& aImage );


/**
 * Create and insert a menu item with an icon and a help message string into
 * \a aSubMenu in \a aMenu.
 *
 * @param aMenu is the menu to add the new submenu item.
 * @param aSubMenu is the submenu to add the new menu.
 * @param aId is the command ID for the new menu item.
 * @param aText is the string for the new menu item.
 * @param aHelpText is the help message string for the new menu item.
 * @param aImage is the icon to add to the new menu item.
 * @return a pointer to the new created wxMenuItem.
 */
KICOMMON_API wxMenuItem* AddMenuItem( wxMenu* aMenu, wxMenu* aSubMenu, int aId,
                                      const wxString& aText, const wxString& aHelpText,
                                      const wxBitmapBundle& aImage );
}

KICOMMON_API SEVERITY SeverityFromString( const wxString& aSeverity );

KICOMMON_API wxString SeverityToString( const SEVERITY& aSeverity );

/**
 * macOS-styled wxCheckBox subclass that bypasses Windows DarkMode_Explorer's
 * black unchecked glyph by rendering vector macOS checkboxes when owner-drawn.
 */
class KICOMMON_API KI_MAC_CHECKBOX : public wxCheckBox
{
public:
    KI_MAC_CHECKBOX() = default;

    KI_MAC_CHECKBOX( wxWindow* aParent, wxWindowID aId, const wxString& aLabel,
                     const wxPoint& aPos = wxDefaultPosition, const wxSize& aSize = wxDefaultSize,
                     long aStyle = 0, const wxValidator& aValidator = wxDefaultValidator,
                     const wxString& aName = wxASCII_STR( wxCheckBoxNameStr ) );

    bool Create( wxWindow* aParent, wxWindowID aId, const wxString& aLabel,
                 const wxPoint& aPos = wxDefaultPosition, const wxSize& aSize = wxDefaultSize,
                 long aStyle = 0, const wxValidator& aValidator = wxDefaultValidator,
                 const wxString& aName = wxASCII_STR( wxCheckBoxNameStr ) );

    bool SetForegroundColour( const wxColour& aColour ) override;

protected:
#ifdef __WXMSW__
    void MSWDrawButtonBitmap( wxDC& aDc, const wxRect& aRect, int aFlags ) override;
#endif
};

/**
 * macOS-styled wxRadioButton subclass that renders clean vector radio rings.
 */
class KICOMMON_API KI_MAC_RADIOBUTTON : public wxRadioButton
{
public:
    KI_MAC_RADIOBUTTON() = default;

    KI_MAC_RADIOBUTTON( wxWindow* aParent, wxWindowID aId, const wxString& aLabel,
                        const wxPoint& aPos = wxDefaultPosition, const wxSize& aSize = wxDefaultSize,
                        long aStyle = 0, const wxValidator& aValidator = wxDefaultValidator,
                        const wxString& aName = wxASCII_STR( wxRadioButtonNameStr ) );

    bool Create( wxWindow* aParent, wxWindowID aId, const wxString& aLabel,
                 const wxPoint& aPos = wxDefaultPosition, const wxSize& aSize = wxDefaultSize,
                 long aStyle = 0, const wxValidator& aValidator = wxDefaultValidator,
                 const wxString& aName = wxASCII_STR( wxRadioButtonNameStr ) );

    bool SetForegroundColour( const wxColour& aColour ) override;

protected:
#ifdef __WXMSW__
    void MSWDrawButtonBitmap( wxDC& aDc, const wxRect& aRect, int aFlags ) override;
#endif
};

#endif // UI_COMMON_H
