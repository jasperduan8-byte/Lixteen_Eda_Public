/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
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


#ifndef PANEL_SETUP_RULES_H
#define PANEL_SETUP_RULES_H

#include <lixteen/pcb/drc_rule_studio.h>
#include <wx/regex.h>
#include <panel_setup_rules_base.h>

class DRC;
class DRC_RULE;
class PAGED_DIALOG;
class PCB_EDIT_FRAME;
class SCINTILLA_TRICKS;
class HTML_MESSAGE_BOX;
class wxCheckBox;
class wxGrid;
class wxGridEvent;


class PANEL_SETUP_RULES : public PANEL_SETUP_RULES_BASE
{
public:
    PANEL_SETUP_RULES( wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame );
    ~PANEL_SETUP_RULES( ) override;

    void ImportSettingsFrom( BOARD* aBoard );

    wxString GetRulesText() const;
    void     SetRulesText( const wxString& aText, bool aCompile = true );
    void     ApplyEditorTheme( bool aDark );
    void     RefreshBoardContextChoices();
    bool     InsertRuleFromTemplate( int aTemplateIdx, const wxString& aRuleName,
                                     const wxString& aTargetA, const wxString& aTargetBOrLayer,
                                     const wxString& aVal1Mm, const wxString& aVal2Mm );
    bool     CompileRulesNow();
    bool     HasCompileErrors() const { return m_lastCompileHasError; }

    // Lixteen P0/P1 Unified Visual Rule Tree, Conflict Simulator & Board-Region Wizard APIs
    void     SwitchStudioView( bool aVisualMode );
    void     SwitchBottomToolTab( bool aShowConflictSim );
    void     SwitchBottomToolTabIndex( int aTabIndex ); // 0=Builder, 1=ConflictSim, 2=AreaWizard
    bool     ApplyAreaWizardPreset( int aPresetIdx, const wxString& aAreaName,
                                    const wxString& aLayer = wxEmptyString, double aValMm = -1.0 );
    void     SyncManagedBlocksFromDisk();
    size_t   GetVisualUserRuleCount() const { return m_doc.user_rules_priority_order.size(); }
    wxString GetConflictWinnerRuleName() const;
    bool     AddVisualRuleFromBuilder();
    bool     ToggleSelectedVisualRule();
    bool     MoveSelectedVisualRule( int aDelta );
    void     SetConflictProbeClasses( const wxString& aClassA, const wxString& aClassB );
    void     RunConflictSimulation();

private:
    class RulePriorityDiagramPanel;

    void buildVisualRuleStudioUi();
    void syncDocumentFromEditor();
    void commitDocumentToEditor( bool aCompile = true );
    void refreshVisualRuleGrid();
    void populateVisualScopeChoices();
    void refreshScopeValueCombo( wxChoice* aKindChoice, wxComboBox* aValCombo );
    void updateVisualBuilderFieldsForConstraint();
    void loadSelectedRuleIntoBuilder();
    void importConflictProbesFromSelection();
    void highlightSelectedVisualRuleOnCanvas();
    void onUnitsChanged( wxCommandEvent& aEvent );
    void onVisualGridSelectCell( wxGridEvent& aEvent );
    void onVisualGridDoubleClick( wxGridEvent& aEvent );
    bool isImperial() const;
    int  getSelectedUserRuleIndex() const;

    void onScintillaCharAdded( wxStyledTextEvent &aEvent );

    void OnSyntaxHelp( wxHyperlinkEvent& aEvent ) override;
    void OnCompile( wxCommandEvent& event ) override;
    void OnErrorLinkClicked( wxHtmlLinkEvent& event ) override;
    void onCharHook( wxKeyEvent& aEvent );
    void OnContextMenu( wxMouseEvent& event ) override;
    void OnBuilderTemplateChanged( wxCommandEvent& aEvent ) override;
    void OnBuilderInsertClick( wxCommandEvent& aEvent ) override;
    void OnShowMatching();

    void updateBuilderUiForTemplate( int aTplIdx );
    void checkPlausibility( const std::vector<std::shared_ptr<DRC_RULE>>& aRules );

    bool TransferDataToWindow() override;
    bool TransferDataFromWindow() override;

    PCB_EDIT_FRAME*   m_frame;
    SCINTILLA_TRICKS* m_scintillaTricks;
    wxString          m_originalText;
    bool              m_lastCompileHasError = false;

    wxRegEx           m_netClassRegex;
    wxRegEx           m_netNameRegex;
    wxRegEx           m_typeRegex;
    wxRegEx           m_viaTypeRegex;
    wxRegEx           m_padTypeRegex;
    wxRegEx           m_pinTypeRegex;
    wxRegEx           m_fabPropRegex;
    wxRegEx           m_shapeRegex;
    wxRegEx           m_padShapeRegex;
    wxRegEx           m_padConnectionsRegex;
    wxRegEx           m_zoneConnStyleRegex;
    wxRegEx           m_lineStyleRegex;
    wxRegEx           m_hJustRegex;
    wxRegEx           m_vJustRegex;

    HTML_MESSAGE_BOX* m_helpWindow;

    // Lixteen P0 Visual Rule Tree + No-Code Builder + Conflict Simulator state
    lixteen::pcb::DruRuleDocument m_doc;
    bool                          m_visualMode            = true;
    bool                          m_showConflictTab       = false;
    bool                          m_showManagedInGrid     = true;
    wxString                      m_lastConflictWinner;

    wxPanel*                      m_studioModeBar         = nullptr;
    wxButton*                     m_btnViewVisual         = nullptr;
    wxButton*                     m_btnViewSource         = nullptr;
    wxButton*                     m_btnQuickCompile       = nullptr;
    wxStaticText*                 m_studioStatusBadge     = nullptr;

    wxPanel*                      m_visualStudioPane      = nullptr;
    RulePriorityDiagramPanel*     m_priorityDiagram       = nullptr;
    wxGrid*                       m_visualRulesGrid       = nullptr;
    wxCheckBox*                   m_cbShowManaged         = nullptr;
    wxButton*                     m_btnRuleToggle         = nullptr;
    wxButton*                     m_btnRuleMoveUp         = nullptr;
    wxButton*                     m_btnRuleMoveDown       = nullptr;
    wxButton*                     m_btnRuleDuplicate      = nullptr;
    wxButton*                     m_btnRuleDelete         = nullptr;
    wxButton*                     m_btnRuleHighlight      = nullptr;

    int                           m_bottomToolTabIdx      = 0;
    wxButton*                     m_btnSubBuilder         = nullptr;
    wxButton*                     m_btnSubConflict        = nullptr;
    wxButton*                     m_btnSubAreaWizard      = nullptr;
    wxPanel*                      m_subBuilderPane        = nullptr;
    wxPanel*                      m_subConflictPane       = nullptr;
    wxPanel*                      m_subAreaPane           = nullptr;

    // P1-2 Board-Region (Rule Area) Quick-Wizard controls
    wxComboBox*                   m_areaNameCombo         = nullptr;
    wxChoice*                     m_areaPresetChoice      = nullptr;
    wxChoice*                     m_areaLayerChoice       = nullptr;
    wxTextCtrl*                   m_areaValCtrl           = nullptr;
    wxStaticText*                 m_areaValLbl            = nullptr;
    wxStaticText*                 m_areaSummaryLbl        = nullptr;
    wxButton*                     m_areaGenerateBtn       = nullptr;

    // Visual No-Code Builder controls
    wxTextCtrl*                   m_visRuleName           = nullptr;
    wxChoice*                     m_visConstraintChoice   = nullptr;
    wxChoice*                     m_visLayerChoice        = nullptr;
    wxChoice*                     m_visScopeAKind         = nullptr;
    wxComboBox*                   m_visScopeAVal          = nullptr;
    wxStaticText*                 m_visScopeBLbl          = nullptr;
    wxChoice*                     m_visScopeBKind         = nullptr;
    wxComboBox*                   m_visScopeBVal          = nullptr;
    wxStaticText*                 m_visValLbl             = nullptr;
    bool                          m_visValueImperial      = false;
    wxTextCtrl*                   m_visValCtrl            = nullptr;
    wxComboBox*                   m_visDisallowCombo      = nullptr;
    wxButton*                     m_visAddRuleBtn         = nullptr;
    wxButton*                     m_visUpdateRuleBtn      = nullptr;
    wxStaticText*                 m_visPreviewLbl         = nullptr;

    // Conflict Simulator ("哪条规则生效？") controls
    wxChoice*                     m_simConstraintChoice   = nullptr;
    wxChoice*                     m_simLayerChoice        = nullptr;
    wxComboBox*                   m_simObjANetClass       = nullptr;
    wxComboBox*                   m_simObjAArea           = nullptr;
    wxChoice*                     m_simObjAType           = nullptr;
    wxComboBox*                   m_simObjBNetClass       = nullptr;
    wxChoice*                     m_simObjBType           = nullptr;
    wxButton*                     m_simImportSelBtn       = nullptr;
    wxButton*                     m_simRunBtn             = nullptr;
    wxGrid*                       m_simResultGrid         = nullptr;
    wxStaticText*                 m_simSummaryLbl         = nullptr;

    std::vector<wxString>         m_cachedNetClasses;
    std::vector<wxString>         m_cachedCompClasses;
    std::vector<wxString>         m_cachedRuleAreas;
    std::vector<wxString>         m_cachedCopperLayers;
};

#endif //PANEL_SETUP_RULES_H
