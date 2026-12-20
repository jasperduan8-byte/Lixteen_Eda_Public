///////////////////////////////////////////////////////////////////////////
// Lixteen EDA Custom Rules Studio Base Panel
///////////////////////////////////////////////////////////////////////////

#pragma once

#include <wx/artprov.h>
#include <wx/xrc/xmlres.h>
#include <wx/intl.h>
class STD_BITMAP_BUTTON;
class WX_HTML_REPORT_BOX;

#include <wx/string.h>
#include <wx/stattext.h>
#include <wx/gdicmn.h>
#include <wx/font.h>
#include <wx/colour.h>
#include <wx/settings.h>
#include <wx/hyperlink.h>
#include <wx/sizer.h>
#include <wx/stc/stc.h>
#include <wx/bmpbuttn.h>
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/icon.h>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/textctrl.h>
#include <wx/html/htmlwin.h>
#include <wx/panel.h>

class PANEL_SETUP_RULES_BASE : public wxPanel
{
	protected:
		wxPanel*            m_builderCard;
		wxStaticText*       m_title;
		wxHyperlinkCtrl*    m_syntaxHelp;
		wxChoice*           m_builderTemplateChoice;
		wxTextCtrl*         m_builderRuleName;
		wxStaticText*       m_builderTargetALabel;
		wxComboBox*         m_builderTargetA;
		wxStaticText*       m_builderTargetBLabel;
		wxComboBox*         m_builderTargetB;
		wxStaticText*       m_builderVal1Label;
		wxTextCtrl*         m_builderVal1;
		wxStaticText*       m_builderVal2Label;
		wxTextCtrl*         m_builderVal2;
		wxButton*           m_builderInsertBtn;
		wxButton*           m_builderCheckBtn;
		wxBoxSizer*         m_topMargin;
		wxStyledTextCtrl*   m_textEditor;
		STD_BITMAP_BUTTON*  m_compileButton;
		WX_HTML_REPORT_BOX* m_errorsReport;

		virtual void OnSyntaxHelp( wxHyperlinkEvent& event ) { event.Skip(); }
		virtual void OnContextMenu( wxMouseEvent& event ) { event.Skip(); }
		virtual void OnCompile( wxCommandEvent& event ) { event.Skip(); }
		virtual void OnErrorLinkClicked( wxHtmlLinkEvent& event ) { event.Skip(); }
		virtual void OnBuilderTemplateChanged( wxCommandEvent& event ) { event.Skip(); }
		virtual void OnBuilderInsertClick( wxCommandEvent& event ) { event.Skip(); }

	public:
		PANEL_SETUP_RULES_BASE( wxWindow* parent, wxWindowID id = wxID_ANY,
		                        const wxPoint& pos = wxDefaultPosition,
		                        const wxSize& size = wxSize( -1, -1 ),
		                        long style = wxTAB_TRAVERSAL,
		                        const wxString& name = wxEmptyString );

		~PANEL_SETUP_RULES_BASE();
};
