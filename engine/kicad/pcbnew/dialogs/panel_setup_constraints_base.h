///////////////////////////////////////////////////////////////////////////
// Lixteen EDA macOS-styled PCB Constraints Base Panel
///////////////////////////////////////////////////////////////////////////

#pragma once

#include <wx/artprov.h>
#include <wx/xrc/xmlres.h>
#include <wx/intl.h>
#include <wx/string.h>
#include <wx/stattext.h>
#include <wx/gdicmn.h>
#include <wx/font.h>
#include <wx/colour.h>
#include <wx/settings.h>
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/icon.h>
#include <wx/statbmp.h>
#include <wx/textctrl.h>
#include <wx/valtext.h>
#include <wx/sizer.h>
#include <wx/checkbox.h>
#include <wx/spinctrl.h>
#include <wx/scrolwin.h>
#include <wx/panel.h>

#include <utility>
#include <vector>

class PANEL_SETUP_CONSTRAINTS_BASE : public wxPanel
{
	protected:
		wxPanel*        m_cardCopper;
		wxPanel*        m_cardHoles;
		wxPanel*        m_cardUVias;
		wxPanel*        m_cardSilk;
		wxPanel*        m_cardZoneAndGeom;

		wxStaticBitmap* m_bitmapClearance;
		wxStaticText*   m_clearanceTitle;
		wxTextCtrl*     m_clearanceCtrl;
		wxStaticText*   m_clearanceUnits;

		wxStaticBitmap* m_bitmapMinTrackWidth;
		wxStaticText*   m_TrackMinWidthTitle;
		wxTextCtrl*     m_TrackMinWidthCtrl;
		wxStaticText*   m_TrackMinWidthUnits;

		wxStaticBitmap* m_bitmapMinConn;
		wxStaticText*   m_MinConnTitle;
		wxTextCtrl*     m_MinConnCtrl;
		wxStaticText*   m_MinConnUnits;

		wxStaticBitmap* m_bitmapMinViaAnnulus;
		wxStaticText*   m_ViaMinAnnulusTitle;
		wxTextCtrl*     m_ViaMinAnnulusCtrl;
		wxStaticText*   m_ViaMinAnnulusUnits;

		wxStaticBitmap* m_bitmapMinViaDiameter;
		wxStaticText*   m_ViaMinTitle;
		wxTextCtrl*     m_SetViasMinSizeCtrl;
		wxStaticText*   m_ViaMinUnits;

		wxStaticBitmap* m_bitmapHoleClearance;
		wxStaticText*   m_HoleClearanceLabel;
		wxTextCtrl*     m_HoleClearanceCtrl;
		wxStaticText*   m_HoleClearanceUnits;

		wxStaticBitmap* m_bitmapEdgeClearance;
		wxStaticText*   m_EdgeClearanceLabel;
		wxTextCtrl*     m_EdgeClearanceCtrl;
		wxStaticText*   m_EdgeClearanceUnits;

		wxStaticBitmap* m_bitmapMinGrooveWidth;
		wxStaticText*   m_minGrooveWidthLabel;
		wxTextCtrl*     m_minGrooveWidthCtrl;
		wxStaticText*   m_minGrooveWidthUnits;

		wxStaticBitmap* m_bitmapMinViaDrill;
		wxStaticText*   m_MinDrillTitle;
		wxTextCtrl*     m_MinDrillCtrl;
		wxStaticText*   m_MinDrillUnits;

		wxStaticBitmap* m_bitmapMinHoleClearance;
		wxStaticText*   m_HoleToHoleTitle;
		wxTextCtrl*     m_SetHoleToHoleCtrl;
		wxStaticText*   m_HoleToHoleUnits;

		wxStaticBitmap* m_bitmapMinuViaDiameter;
		wxStaticText*   m_uviaMinSizeLabel;
		wxTextCtrl*     m_uviaMinSizeCtrl;
		wxStaticText*   m_uviaMinSizeUnits;

		wxStaticBitmap* m_bitmapMinuViaDrill;
		wxStaticText*   m_uviaMinDrillLabel;
		wxTextCtrl*     m_uviaMinDrillCtrl;
		wxStaticText*   m_uviaMinDrillUnits;

		wxStaticText*   m_silkClearanceLabel;
		wxTextCtrl*     m_silkClearanceCtrl;
		wxStaticText*   m_silkClearanceUnits;

		wxStaticText*   m_textHeightLabel;
		wxTextCtrl*     m_textHeightCtrl;
		wxStaticText*   m_textHeightUnits;

		wxStaticText*   m_textThicknessLabel;
		wxTextCtrl*     m_textThicknessCtrl;
		wxStaticText*   m_textThicknessUnits;

		wxStaticText*   m_maxErrorTitle;
		wxTextCtrl*     m_maxErrorCtrl;
		wxStaticText*   m_maxErrorUnits;
		wxStaticText*   m_stCircleToPolyWarning;

		wxStaticBitmap* m_filletBitmap;
		wxCheckBox*     m_allowExternalFilletsOpt;

		wxStaticBitmap* m_spokeBitmap;
		wxStaticText*   m_minResolvedSpokesLabel;
		wxSpinCtrl*     m_minResolvedSpokeCountCtrl;

		wxCheckBox*     m_useHeightForLengthCalcs;

		std::vector<std::pair<wxTextCtrl*, wxStaticText*>> m_dualUnitHints;

	public:
		wxScrolledWindow* m_scrolledWindow;

		PANEL_SETUP_CONSTRAINTS_BASE( wxWindow* parent, wxWindowID id = wxID_ANY,
		                              const wxPoint& pos = wxDefaultPosition,
		                              const wxSize& size = wxSize( -1, -1 ),
		                              long style = wxTAB_TRAVERSAL,
		                              const wxString& name = wxEmptyString );

		~PANEL_SETUP_CONSTRAINTS_BASE();
};
