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

#include <lixteen/util/length_text.h>
#include <lixteen/pcb/drc_draft_files.h>
#include <wx/file.h>
#include <bitmaps.h>
#include <common.h>
#include <confirm.h>
#include <lixteen_theme_bridge.h>
#include <widgets/std_bitmap_button.h>
#include <widgets/paged_dialog.h>
#include <pcb_edit_frame.h>
#include <pcbexpr_evaluator.h>
#include <board.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <project/component_class_settings.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <settings/common_settings.h>
#include <project.h>
#include <string_utils.h>
#include <tool/tool_manager.h>
#include <panel_setup_rules.h>
#include <widgets/wx_html_report_box.h>
#include <dialogs/html_message_box.h>
#include <scintilla_tricks.h>
#include <drc/drc_rule.h>
#include <drc/drc_rule_condition.h>
#include <drc/drc_rule_parser.h>
#include <tools/drc_tool.h>
#include <pgm_base.h>
#include <wildcards_and_files_ext.h>
#include <regex>
#include <unordered_map>
#include <properties/property.h>
#include <properties/property_mgr.h>
#include <netclass.h>
#include <component_classes/component_class_assignment_rule.h>
#include <eda_units.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <zone.h>
#include <widgets/ui_common.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/grid.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment(lib, "uxtheme.lib")
#endif
#endif

PANEL_SETUP_RULES::PANEL_SETUP_RULES( wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame ) :
        PANEL_SETUP_RULES_BASE( aParentWindow ),
        m_frame( aFrame ),
        m_scintillaTricks( nullptr ),
        m_lastCompileHasError( false ),
        m_helpWindow( nullptr )
{
    m_scintillaTricks = new SCINTILLA_TRICKS( m_textEditor, wxT( "()" ), false,
            // onAcceptFn
            [this]( wxKeyEvent& aEvent )
            {
                wxPostEvent( PAGED_DIALOG::GetDialog( this ),
                             wxCommandEvent( wxEVT_COMMAND_BUTTON_CLICKED, wxID_OK ) );
            },
            // onCharFn
            [this]( wxStyledTextEvent& aEvent )
            {
                onScintillaCharAdded( aEvent );
            } );

    m_textEditor->AutoCompSetSeparator( '|' );

    m_netClassRegex.Compile( "^NetClass\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_netNameRegex.Compile( "^NetName\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_typeRegex.Compile( "^Type\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_viaTypeRegex.Compile( "^Via_Type\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_padTypeRegex.Compile( "^Pad_Type\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_pinTypeRegex.Compile( "^Pin_Type\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_fabPropRegex.Compile( "^Fabrication_Property\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_shapeRegex.Compile( "^Shape\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_padShapeRegex.Compile( "^Pad_Shape\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_padConnectionsRegex.Compile( "^Pad_Connections\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_zoneConnStyleRegex.Compile( "^Zone_Connection_Style\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_lineStyleRegex.Compile( "^Line_Style\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_hJustRegex.Compile( "^Horizontal_Justification\\s*[!=]=\\s*$", wxRE_ADVANCED );
    m_vJustRegex.Compile( "^Vertical_Justification\\s*[!=]=\\s*$", wxRE_ADVANCED );

    m_compileButton->SetBitmap( KiBitmapBundle( BITMAPS::drc ) );

    m_textEditor->SetZoom( Pgm().GetCommonSettings()->m_Appearance.text_editor_zoom );

    m_textEditor->UsePopUp( 0 );
    m_textEditor->Bind( wxEVT_CHAR_HOOK, &PANEL_SETUP_RULES::onCharHook, this );

    RefreshBoardContextChoices();
    updateBuilderUiForTemplate( 0 );
    buildVisualRuleStudioUi();

    if( m_frame )
        m_frame->Bind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_RULES::onUnitsChanged, this );

    const bool dark = PgmOrNull() && Pgm().GetCommonSettings()
                      && ( Pgm().GetCommonSettings()->m_Appearance.app_theme == APP_THEME::DARK );
    ApplyEditorTheme( dark );
}


PANEL_SETUP_RULES::~PANEL_SETUP_RULES( )
{
    if( m_frame )
        m_frame->Unbind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_RULES::onUnitsChanged, this );
    m_textEditor->Unbind( wxEVT_CHAR_HOOK, &PANEL_SETUP_RULES::onCharHook, this );
    Pgm().GetCommonSettings()->m_Appearance.text_editor_zoom = m_textEditor->GetZoom();

    delete m_scintillaTricks;
    m_scintillaTricks = nullptr;

    if( m_helpWindow )
        m_helpWindow->Destroy();
};


void PANEL_SETUP_RULES::onCharHook( wxKeyEvent& aEvent )
{
    if( aEvent.GetKeyCode() == WXK_ESCAPE && !m_textEditor->AutoCompActive() )
    {
        if( m_originalText != m_textEditor->GetText() )
        {
            if( IsOK( wxGetTopLevelParent( this ), _( "Cancel Changes?" ) ) )
            {
                m_textEditor->SetText( m_originalText );
                m_textEditor->SelectAll();
            }

            return;
        }
    }

    aEvent.Skip();
}


void PANEL_SETUP_RULES::OnContextMenu(wxMouseEvent &event)
{
    wxMenu   menu;

    menu.Append( wxID_UNDO, _( "Undo" ) );
    menu.Append( wxID_REDO, _( "Redo" ) );

    menu.AppendSeparator();

    menu.Append( 1, _( "Cut" ) );       // Don't use wxID_CUT, wxID_COPY, etc.  On Mac (at least),
    menu.Append( 2, _( "Copy" ) );      // wxWidgets never delivers them to us.
    menu.Append( 3, _( "Paste" ) );
    menu.Append( 4, _( "Delete" ) );

    menu.AppendSeparator();

    menu.Append( 5, _( "Select All" ) );

    menu.AppendSeparator();

    menu.Append( wxID_ZOOM_IN, _( "Zoom In" ) );
    menu.Append( wxID_ZOOM_OUT, _( "Zoom Out" ) );

    menu.AppendSeparator();

    menu.Append( 6, _( "Show Matching Items" ) );

    switch( GetPopupMenuSelectionFromUser( menu ) )
    {
    case wxID_UNDO:
        m_textEditor->Undo();
        break;
    case wxID_REDO:
        m_textEditor->Redo();
        break;

    case 1:
        m_textEditor->Cut();
        break;
    case 2:
        m_textEditor->Copy();
        break;
    case 3:
        m_textEditor->Paste();
        break;
    case 4:
    {
        long from, to;
        m_textEditor->GetSelection( &from, &to );

        if( to > from )
            m_textEditor->DeleteRange( from, to );

        break;
    }

    case 5:
        m_textEditor->SelectAll();
        break;

    case wxID_ZOOM_IN:
        m_textEditor->ZoomIn();
        break;
    case wxID_ZOOM_OUT:
        m_textEditor->ZoomOut();
        break;

    case 6: OnShowMatching(); break;
    }
}


void PANEL_SETUP_RULES::OnShowMatching()
{
    m_errorsReport->Clear();

    if( m_frame->Prj().IsNullProject() )
    {
        m_errorsReport->Report( _( "Cannot show matching items without an open project." ), RPT_SEVERITY_ERROR );
        m_errorsReport->Flush();
        return;
    }

    const wxString text = m_textEditor->GetText();
    const int      cursorPos = m_textEditor->GetCurrentPos();
    const int      cursorLine = m_textEditor->LineFromPosition( cursorPos ) + 1;
    const int      cursorCol = cursorPos - m_textEditor->PositionFromLine( cursorLine - 1 ) + 1;

    std::vector<std::shared_ptr<DRC_RULE>> rules;

    try
    {
        std::function<bool( wxString* )> resolver =
                [&]( wxString* token ) -> bool
                {
                    if( IsComponentClassSelector( *token ) )
                        return false;

                    return m_frame->GetBoard()->ResolveTextVar( token, 0 );
                };

        wxString rulesText = m_frame->GetBoard()->ConvertCrossReferencesToKIIDs( text );
        rulesText = ExpandTextVars( rulesText, &resolver );

        DRC_RULES_PARSER parser( rulesText, _( "DRC rules" ) );
        parser.Parse( rules, m_errorsReport );
    }
    catch( PARSE_ERROR& pe )
    {
        m_errorsReport->Report( wxString::Format( wxT( "%s <a href='%d:%d'>%s</a>%s" ), _( "ERROR:" ), pe.lineNumber,
                                                  pe.byteIndex, pe.ParseProblem(), wxEmptyString ),
                                RPT_SEVERITY_ERROR );
        m_errorsReport->Flush();
        return;
    }

    wxString targetRuleName;
    bool     foundRule = false;

    try
    {
        std::string     utf8( text.mb_str( wxConvUTF8 ) );
        DRC_RULES_LEXER lex( utf8, _( "DRC rules" ) );

        struct RuleFrame
        {
            int      depth;
            int      startLine;
            int      startCol;
            wxString name;
        };

        std::vector<RuleFrame> ruleStack;
        int                    depth = 0;

        for( ;; )
        {
            int tok = lex.NextTok();

            if( tok == DSN_EOF )
                break;

            if( tok == DSN_LEFT )
            {
                int leftLine = lex.CurLineNumber();
                int leftCol = lex.CurOffset();

                depth++;

                int sub = lex.NextTok();

                if( sub == DRCRULE_T::T_rule )
                {
                    wxString name;
                    int      nameTok = lex.NextTok();

                    if( DSNLEXER::IsSymbol( nameTok ) )
                        name = wxString::FromUTF8( lex.CurText() );

                    ruleStack.push_back( { depth, leftLine, leftCol, name } );
                }
                else if( sub == DSN_LEFT )
                {
                    depth++;
                }
                else if( sub == DSN_RIGHT )
                {
                    depth--;
                }
                else if( sub == DSN_EOF )
                {
                    break;
                }
            }
            else if( tok == DSN_RIGHT )
            {
                if( !ruleStack.empty() && ruleStack.back().depth == depth )
                {
                    RuleFrame opened = ruleStack.back();
                    ruleStack.pop_back();

                    int endLine = lex.CurLineNumber();
                    int endCol = lex.CurOffset();

                    bool afterStart = cursorLine > opened.startLine
                                      || ( cursorLine == opened.startLine && cursorCol >= opened.startCol );
                    bool beforeEnd = cursorLine < endLine || ( cursorLine == endLine && cursorCol <= endCol );

                    if( afterStart && beforeEnd )
                    {
                        targetRuleName = opened.name;
                        foundRule = true;
                        break;
                    }
                }

                depth--;
            }
        }
    }
    catch( IO_ERROR& e )
    {
        m_errorsReport->Report( wxString::Format( _( "Could not scan rules text: %s" ), e.What() ),
                                RPT_SEVERITY_ERROR );
        m_errorsReport->Flush();
        return;
    }

    if( !foundRule )
    {
        m_errorsReport->Report( _( "Place the cursor inside a (rule ...) block to show matching "
                                   "items." ),
                                RPT_SEVERITY_ACTION );
        m_errorsReport->Flush();
        return;
    }

    if( targetRuleName.IsEmpty() )
    {
        m_errorsReport->Report( _( "The rule under the cursor has no name; add a name to identify "
                                   "it." ),
                                RPT_SEVERITY_ERROR );
        m_errorsReport->Flush();
        return;
    }

    std::shared_ptr<DRC_RULE> targetRule;

    for( const auto& rule : rules )
    {
        if( rule->m_Name == targetRuleName )
        {
            targetRule = rule;
            break;
        }
    }

    if( !targetRule )
    {
        m_errorsReport->Report( wxString::Format( _( "Rule '%s' could not be located after "
                                                     "parsing." ),
                                                  targetRuleName ),
                                RPT_SEVERITY_ERROR );
        m_errorsReport->Flush();
        return;
    }

    if( targetRule->m_Condition && !targetRule->m_Condition->GetExpression().IsEmpty()
        && !targetRule->m_Condition->Compile( m_errorsReport ) )
    {
        m_errorsReport->Flush();
        return;
    }

    std::shared_ptr<DRC_ENGINE> engine = m_frame->GetBoard()->GetDesignSettings().m_DRCEngine;

    if( !engine )
    {
        m_errorsReport->Report( _( "DRC engine not available." ), RPT_SEVERITY_ERROR );
        m_errorsReport->Flush();
        return;
    }

    std::vector<BOARD_ITEM*> allMatches = engine->GetItemsMatchingRule( targetRule, m_errorsReport );

    std::vector<BOARD_ITEM*> matches;

    for( BOARD_ITEM* item : allMatches )
    {
        switch( item->Type() )
        {
        case PCB_NETINFO_T:
        case PCB_GENERATOR_T:
        case PCB_GROUP_T: continue;
        default: matches.push_back( item ); break;
        }
    }

    m_frame->FocusOnItems( matches );

    m_errorsReport->Report(
            wxString::Format( _( "Rule '%s': %zu matching item(s)." ), targetRule->m_Name, matches.size() ),
            RPT_SEVERITY_INFO );
    m_errorsReport->Flush();
}


void PANEL_SETUP_RULES::onScintillaCharAdded( wxStyledTextEvent &aEvent )
{
    if( aEvent.GetModifiers() == wxMOD_CONTROL && aEvent.GetKey() == ' ' )
    {
        // This is just a short-cut for do-auto-complete
    }
    else
    {
        PAGED_DIALOG::GetDialog( this )->SetModified();
    }

    m_textEditor->SearchAnchor();

    int currentPos = m_textEditor->GetCurrentPos();
    int startPos = 0;

    for( int line = m_textEditor->LineFromPosition( currentPos ); line > 0; line-- )
    {
        int      lineStart = m_textEditor->PositionFromLine( line );
        wxString beginning = m_textEditor->GetTextRange( lineStart, lineStart + 10 );

        if( beginning.StartsWith( wxT( "(rule " ) ) )
        {
            startPos = lineStart;
            break;
        }
    }

    enum
    {
        NO_CONTEXT,
        STRING,
        SEXPR_OPEN,
        SEXPR_TOKEN,
        SEXPR_STRING,
        STRUCT_REF
    };

    auto isDisallowToken =
            []( const wxString& token ) -> bool
            {
                return token == wxT( "blind_via" )
                    || token == wxT( "buried_via" )
                    || token == wxT( "graphic" )
                    || token == wxT( "hole" )
                    || token == wxT( "micro_via" )
                    || token == wxT( "pad" )
                    || token == wxT( "text" )
                    || token == wxT( "through_via" )
                    || token == wxT( "track" )
                    || token == wxT( "via" )
                    || token == wxT( "zone" );
            };

    auto isConstraintTypeToken =
            []( const wxString& token ) -> bool
            {
                return token == wxT( "annular_width" )
                    || token == wxT( "assertion" )
                    || token == wxT( "clearance" )
                    || token == wxT( "connection_width" )
                    || token == wxT( "courtyard_clearance" )
                    || token == wxT( "diff_pair_gap" )
                    || token == wxT( "diff_pair_uncoupled" )
                    || token == wxT( "disallow" )
                    || token == wxT( "edge_clearance" )
                    || token == wxT( "length" )
                    || token == wxT( "hole_clearance" )
                    || token == wxT( "hole_size" )
                    || token == wxT( "hole_to_hole" )
                    || token == wxT( "min_resolved_spokes" )
                    || token == wxT( "physical_clearance" )
                    || token == wxT( "physical_hole_clearance" )
                    || token == wxT( "silk_clearance" )
                    || token == wxT( "skew" )
                    || token == wxT( "solder_mask_expansion" )
                    || token == wxT( "solder_paste_abs_margin" )
                    || token == wxT( "solder_paste_rel_margin" )
                    || token == wxT( "text_height" )
                    || token == wxT( "text_thickness" )
                    || token == wxT( "thermal_relief_gap" )
                    || token == wxT( "thermal_spoke_width" )
                    || token == wxT( "track_width" )
                    || token == wxT( "track_angle" )
                    || token == wxT( "track_segment_length" )
                    || token == wxT( "via_count" )
                    || token == wxT( "via_diameter" )
                    || token == wxT( "zone_connection" );
            };

    std::stack<wxString> sexprs;
    wxString             partial;
    wxString             last;
    wxString             constraintType;
    int                  context = NO_CONTEXT;
    int                  expr_context = NO_CONTEXT;

    for( int i = startPos; i < currentPos; ++i )
    {
        wxChar c = m_textEditor->GetCharAt( i );

        if( c == '\\' )
        {
            i++;  // skip escaped char
        }
        else if( context == STRING )
        {
            if( c == '"' )
            {
                context = NO_CONTEXT;
            }
            else
            {
                if( expr_context == STRING )
                {
                    if( c == '\'' )
                        expr_context = NO_CONTEXT;
                    else
                        partial += c;
                }
                else if( c == '\'' )
                {
                    last = partial;
                    partial = wxEmptyString;
                    expr_context = STRING;
                }
                else if( c == '.' )
                {
                    partial = wxEmptyString;
                    expr_context = STRUCT_REF;
                }
                else
                {
                    partial += c;
                }
            }
        }
        else if( c == '"' )
        {
            last = partial;
            partial = wxEmptyString;
            context = STRING;
        }
        else if( c == '(' )
        {
            if( context == SEXPR_OPEN && !partial.IsEmpty() )
            {
                m_textEditor->AutoCompCancel();
                sexprs.push( partial );
            }

            partial = wxEmptyString;
            context = SEXPR_OPEN;
        }
        else if( c == ')' )
        {
            while( !sexprs.empty() && ( sexprs.top() == wxT( "assertion" )
                                     || sexprs.top() == wxT( "disallow" )
                                     || isDisallowToken( sexprs.top() )
                                     || sexprs.top() == wxT( "min_resolved_spokes" )
                                     || sexprs.top() == wxT( "zone_connection" ) ) )
            {
                sexprs.pop();
            }

            if( !sexprs.empty() )
            {
                // Ignore argument-less tokens
                if( partial == wxT( "within_diff_pairs" ) )
                {
                    partial = wxEmptyString;
                }
                else
                {
                    if( sexprs.top() == wxT( "constraint" ) )
                    {
                        constraintType = wxEmptyString;
                    }

                    sexprs.pop();
                }
            }

            context = NO_CONTEXT;
        }
        else if( c == ' ' )
        {
            if( context == SEXPR_OPEN && !partial.IsEmpty() )
            {
                m_textEditor->AutoCompCancel();
                sexprs.push( partial );

                if(    partial == wxT( "constraint" )
                    || partial == wxT( "layer" )
                    || partial == wxT( "severity" ) )
                {
                    context = SEXPR_TOKEN;
                }
                else if( partial == wxT( "rule" )
                      || partial == wxT( "condition" ) )
                {
                    context = SEXPR_STRING;
                }
                else
                {
                    context = NO_CONTEXT;
                }

                partial = wxEmptyString;
                continue;
            }
            else if( partial == wxT( "disallow" )
                  || isDisallowToken( partial )
                  || partial == wxT( "min_resolved_spokes" )
                  || partial == wxT( "zone_connection" ) )
            {
                m_textEditor->AutoCompCancel();
                sexprs.push( partial );

                partial = wxEmptyString;
                context = SEXPR_TOKEN;
                continue;
            }
            else if( partial == wxT( "assertion" ) )
            {
                m_textEditor->AutoCompCancel();
                sexprs.push( partial );

                partial = wxEmptyString;
                context = SEXPR_STRING;
                continue;
            }
            else if( isConstraintTypeToken( partial ) )
            {
                constraintType = partial;
            }

            context = NO_CONTEXT;
        }
        else
        {
            partial += c;
        }
    }

    wxString tokens;

    if( context == SEXPR_OPEN )
    {
        if( sexprs.empty() )
        {
            tokens = wxT( "rule|"
                          "version" );
        }
        else if( sexprs.top() == wxT( "rule" ) )
        {
            tokens = wxT( "condition|"
                          "constraint|"
                          "layer|"
                          "severity" );
        }
        else if( sexprs.top() == wxT( "constraint" ) )
        {
            if( constraintType == wxT( "skew" ) )
                tokens = wxT( "max|min|opt|within_diff_pairs" );
            else
                tokens = wxT( "max|min|opt" );
        }
    }
    else if( context == SEXPR_TOKEN )
    {
        if( sexprs.empty() )
        {
            /* badly formed grammar */
        }
        else if( sexprs.top() == wxT( "constraint" ) )
        {
            tokens = wxT( "annular_width|"
                          "assertion|"
                          "bridged_mask|"
                          "clearance|"
                          "connection_width|"
                          "courtyard_clearance|"
                          "creepage|"
                          "diff_pair_gap|"
                          "diff_pair_uncoupled|"
                          "disallow|"
                          "edge_clearance|"
                          "length|"
                          "hole_clearance|"
                          "hole_size|"
                          "hole_to_hole|"
                          "min_resolved_spokes|"
                          "physical_clearance|"
                          "physical_hole_clearance|"
                          "silk_clearance|"
                          "skew|"
                          "solder_mask_expansion|"
                          "solder_paste_abs_margin|"
                          "solder_paste_rel_margin|"
                          "text_height|"
                          "text_thickness|"
                          "thermal_relief_gap|"
                          "thermal_spoke_width|"
                          "track_width|"
                          "track_angle|"
                          "track_segment_length|"
                          "via_count|"
                          "via_diameter|"
                          "zone_connection" );
        }
        else if( sexprs.top() == wxT( "disallow" ) || isDisallowToken( sexprs.top() ) )
        {
            tokens = wxT( "blind_via|"
                          "buried_via|"
                          "footprint|"
                          "graphic|"
                          "hole|"
                          "micro_via|"
                          "pad|"
                          "text|"
                          "through_via|"
                          "track|"
                          "via|"
                          "zone" );
        }
        else if( sexprs.top() == wxT( "zone_connection" ) )
        {
            tokens = wxT( "none|solid|thermal_reliefs" );
        }
        else if( sexprs.top() == wxT( "min_resolved_spokes" ) )
        {
            tokens = wxT( "0|1|2|3|4" );
        }
        else if( sexprs.top() == wxT( "layer" ) )
        {
            tokens = wxT( "inner|outer|\"x\"" );
        }
        else if( sexprs.top() == wxT( "severity" ) )
        {
            tokens = wxT( "warning|error|ignore|exclusion" );
        }
    }
    else if( context == SEXPR_STRING && !sexprs.empty()
            && ( sexprs.top() == wxT( "condition" ) || sexprs.top() == wxT( "assertion" ) ) )
    {
        m_textEditor->AddText( wxT( "\"" ) );
    }
    else if( context == STRING && !sexprs.empty()
            && ( sexprs.top() == wxT( "condition" ) || sexprs.top() == wxT( "assertion" ) ) )
    {
        if( expr_context == STRUCT_REF )
        {
            PROPERTY_MANAGER&  propMgr = PROPERTY_MANAGER::Instance();
            std::set<wxString> propNames;

            for( const PROPERTY_MANAGER::CLASS_INFO& cls : propMgr.GetAllClasses() )
            {
                const std::vector<PROPERTY_BASE*>& props = propMgr.GetProperties( cls.type );

                for( PROPERTY_BASE* prop : props )
                {
                    // TODO: It would be nice to replace IsHiddenFromRulesEditor with a nickname
                    // system, so that two different properies don't need to be created.  This is
                    // a bigger change than I want to make right now, though.
                    if( prop->IsHiddenFromRulesEditor() )
                        continue;

                    wxString ref( prop->Name() );
                    ref.Replace( wxT( " " ), wxT( "_" ) );
                    propNames.insert( ref );
                }
            }

            for( const wxString& propName : propNames )
                tokens += wxT( "|" ) + propName;

            PCBEXPR_BUILTIN_FUNCTIONS& functions = PCBEXPR_BUILTIN_FUNCTIONS::Instance();

            for( const wxString& funcSig : functions.GetSignatures() )
            {
                if( !funcSig.Contains( "DEPRECATED" ) )
                    tokens += wxT( "|" ) + funcSig;
            }
        }
        else if( expr_context == STRING )
        {
            if( m_netClassRegex.Matches( last ) )
            {
                BOARD_DESIGN_SETTINGS&         bds = m_frame->GetBoard()->GetDesignSettings();
                std::shared_ptr<NET_SETTINGS>& netSettings = bds.m_NetSettings;

                for( const auto& [name, netclass] : netSettings->GetNetclasses() )
                    tokens += wxT( "|" ) + name;
            }
            else if( m_netNameRegex.Matches( last ) )
            {
                BOARD* board = m_frame->GetBoard();

                for( const wxString& netnameCandidate : board->GetNetClassAssignmentCandidates() )
                    tokens += wxT( "|" ) + netnameCandidate;
            }
            else if( m_typeRegex.Matches( last ) )
            {
                tokens = wxT( "Bitmap|"
                              "Dimension|"
                              "Footprint|"
                              "Graphic|"
                              "Group|"
                              "Leader|"
                              "Pad|"
                              "Target|"
                              "Text|"
                              "Text Box|"
                              "Track|"
                              "Via|"
                              "Zone" );
            }
            else if( m_viaTypeRegex.Matches( last ) )
            {
                tokens = wxT( "Through|"
                              "Blind|"
                              "Buried|"
                              "Micro" );
            }
            else if( m_padTypeRegex.Matches( last ) )
            {
                tokens = wxT( "Through-hole|"
                              "SMD|"
                              "Edge connector|"
                              "NPTH, mechanical" );
            }
            else if( m_pinTypeRegex.Matches( last ) )
            {
                tokens = wxT( "Input|"
                              "Output|"
                              "Bidirectional|"
                              "Tri-state|"
                              "Passive|"
                              "Free|"
                              "Unspecified|"
                              "Power input|"
                              "Power output|"
                              "Open collector|"
                              "Open emitter|"
                              "Unconnected" );
            }
            else if( m_fabPropRegex.Matches( last ) )
            {
                tokens = wxT( "None|"
                              "BGA pad|"
                              "Fiducial, global to board|"
                              "Fiducial, local to footprint|"
                              "Test point pad|"
                              "Heatsink pad|"
                              "Castellated pad" );
            }
            else if( m_shapeRegex.Matches( last ) )
            {
                tokens = wxT( "Segment|"
                              "Rectangle|"
                              "Arc|"
                              "Circle|"
                              "Polygon|"
                              "Bezier" );
            }
            else if( m_padShapeRegex.Matches( last ) )
            {
                tokens = wxT( "Circle|"
                              "Rectangle|"
                              "Oval|"
                              "Trapezoid|"
                              "Rounded rectangle|"
                              "Chamfered rectangle|"
                              "Custom" );
            }
            else if( m_padConnectionsRegex.Matches( last ) )
            {
                tokens = wxT( "Inherited|"
                              "None|"
                              "Solid|"
                              "Thermal reliefs|"
                              "Thermal reliefs for PTH" );
            }
            else if( m_zoneConnStyleRegex.Matches( last ) )
            {
                tokens = wxT( "Inherited|"
                              "None|"
                              "Solid|"
                              "Thermal reliefs" );
            }
            else if( m_lineStyleRegex.Matches( last ) )
            {
                tokens = wxT( "Default|"
                              "Solid|"
                              "Dashed|"
                              "Dotted|"
                              "Dash-Dot|"
                              "Dash-Dot-Dot" );
            }
            else if( m_hJustRegex.Matches( last ) )
            {
                tokens = wxT( "Left|"
                              "Center|"
                              "Right" );
            }
            else if( m_vJustRegex.Matches( last ) )
            {
                tokens = wxT( "Top|"
                              "Center|"
                              "Bottom" );
            }
        }
    }

    if( !tokens.IsEmpty() )
        m_scintillaTricks->DoAutocomplete( partial, wxSplit( tokens, '|' ) );
}


void PANEL_SETUP_RULES::OnCompile( wxCommandEvent& event )
{
    m_errorsReport->Clear();
    m_lastCompileHasError = false;
    size_t parsedRuleCount = 0;

    try
    {
        std::vector<std::shared_ptr<DRC_RULE>> dummyRules;

        std::function<bool( wxString* )> resolver =
                [&]( wxString* token ) -> bool
                {
                    if( IsComponentClassSelector( *token ) )
                        return false;

                    return m_frame->GetBoard()->ResolveTextVar( token, 0 );
                };

        wxString rulesText = m_textEditor->GetText();
        rulesText = m_frame->GetBoard()->ConvertCrossReferencesToKIIDs( rulesText );
        rulesText = ExpandTextVars( rulesText, &resolver );

        DRC_RULES_PARSER parser( rulesText, _( "DRC rules" ) );

        parser.Parse( dummyRules, m_errorsReport );
        parsedRuleCount = dummyRules.size();
        checkPlausibility( dummyRules );

        if( !m_errorsReport->HasMessage() )
        {
            m_errorsReport->Report(
                    wxString::Format( _( "✓ 自定义规则语法与引用校验通过（已识别 %zu 条自定义规则）。" ),
                                      parsedRuleCount ),
                    RPT_SEVERITY_ACTION );
        }
    }
    catch( PARSE_ERROR& pe )
    {
        m_lastCompileHasError = true;
        m_errorsReport->Report( wxString::Format( wxT( "%s <a href='%d:%d'>%s</a>%s" ),
                                                  _( "ERROR:" ),
                                                  pe.lineNumber,
                                                  pe.byteIndex,
                                                  pe.ParseProblem(),
                                                  wxEmptyString ),
                                RPT_SEVERITY_ERROR );
    }

    m_errorsReport->Flush();
}


wxString PANEL_SETUP_RULES::GetRulesText() const
{
    return m_textEditor ? m_textEditor->GetText() : wxString();
}


void PANEL_SETUP_RULES::SetRulesText( const wxString& aText, bool aCompile )
{
    if( !m_textEditor )
        return;

    m_textEditor->SetText( aText );
    m_textEditor->Colourise( 0, -1 );

    if( aCompile )
    {
        wxCommandEvent dummy;
        OnCompile( dummy );
    }
    syncDocumentFromEditor();
}


bool PANEL_SETUP_RULES::CompileRulesNow()
{
    wxCommandEvent dummy;
    OnCompile( dummy );
    if( m_studioStatusBadge )
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        if( m_lastCompileHasError )
        {
            m_studioStatusBadge->SetLabel( _( "✕ 存在语法错误（点击查看源码）" ) );
            m_studioStatusBadge->SetForegroundColour( pal.dark ? wxColour( 248, 113, 113 ) : wxColour( 220, 38, 38 ) );
        }
        else
        {
            size_t enUser = 0;
            for( const auto& r : m_doc.user_rules_priority_order )
                if( r.enabled ) ++enUser;
            m_studioStatusBadge->SetLabel( wxString::Format(
                    _( "✓ 语法通过 · 自定义 %zu 条启用 · 托管 %zu 条" ),
                    enUser, m_doc.managed_rules_priority_order.size() ) );
            m_studioStatusBadge->SetForegroundColour( pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 ) );
        }
    }

    return !m_lastCompileHasError;
}


void PANEL_SETUP_RULES::ApplyEditorTheme( bool /*aDark*/ )
{
    const LIXTEEN_UI_PALETTE& pal       = LixteenGetActiveUiPalette();
    const bool                aDark     = pal.dark;
    const wxColour            dlgBg     = pal.chromeBg;
    const wxColour            cardBg    = pal.cardBg;
    const wxColour            inputBg   = pal.inputBg;
    const wxColour            capsuleBg = pal.btnCapsuleBg;
    const wxColour            accent    = pal.accentBlue;
    const wxColour            hairline  = pal.hairline;
    const wxColour            textMain  = pal.textPrimary;
    const wxColour            textMuted = pal.textSecondary;

    SetBackgroundColour( dlgBg );
    SetForegroundColour( textMain );

    auto syncMsw = []( wxWindow* w )
    {
        LixteenSyncMswControlSubtree( w );
    };

    if( m_builderCard )
    {
        m_builderCard->SetBackgroundColour( cardBg );
        m_builderCard->SetForegroundColour( textMain );
        for( wxWindow* ch : m_builderCard->GetChildren() )
        {
            if( ch->GetName() == wxS( "LixteenHairline" ) )
            {
                ch->SetBackgroundColour( hairline );
            }
            else if( dynamic_cast<wxTextCtrl*>( ch ) || dynamic_cast<wxComboBox*>( ch )
                     || dynamic_cast<wxChoice*>( ch ) )
            {
                ch->SetBackgroundColour( inputBg );
                ch->SetForegroundColour( textMain );
                syncMsw( ch );
            }
            else if( ch == m_builderInsertBtn )
            {
                ch->SetBackgroundColour( accent );
                ch->SetForegroundColour( *wxWHITE );
                syncMsw( ch );
            }
            else if( dynamic_cast<wxButton*>( ch ) )
            {
                ch->SetBackgroundColour( capsuleBg );
                ch->SetForegroundColour( textMain );
                syncMsw( ch );
            }
            else if( dynamic_cast<wxStaticText*>( ch ) )
            {
                ch->SetBackgroundColour( cardBg );
                ch->SetForegroundColour( textMain );
            }
        }
    }

    if( m_syntaxHelp )
    {
        m_syntaxHelp->SetBackgroundColour( cardBg );
        m_syntaxHelp->SetNormalColour( accent );
        m_syntaxHelp->SetVisitedColour( accent );
    }

    if( m_compileButton )
    {
        m_compileButton->SetBackgroundColour( capsuleBg );
        m_compileButton->SetForegroundColour( textMain );
        syncMsw( m_compileButton );
    }

    if( m_errorsReport )
    {
        m_errorsReport->SetBackgroundColour( cardBg );
        m_errorsReport->SetForegroundColour( textMain );
        m_errorsReport->Flush();
        syncMsw( m_errorsReport );
    }

    if( m_textEditor )
    {
        const bool isEyeCare   = ( pal.mode == LIXTEEN_THEME_MODE::EYECARE );
        const wxColour edBg      = aDark ? wxColour( 24, 24, 28 ) : ( isEyeCare ? wxColour( 243, 247, 244 ) : wxColour( 252, 252, 254 ) );
        const wxColour edFg      = aDark ? wxColour( 232, 234, 240 ) : pal.textPrimary;
        const wxColour marginBg  = aDark ? wxColour( 32, 33, 38 ) : pal.subBarBg;
        const wxColour marginFg  = aDark ? wxColour( 128, 134, 148 ) : pal.textSecondary;
        const wxColour caretLine = aDark ? wxColour( 38, 40, 48 ) : ( isEyeCare ? wxColour( 224, 234, 228 ) : wxColour( 236, 242, 252 ) );
        const wxColour selBg     = aDark ? wxColour( 44, 86, 142 ) : pal.accentBlueSoftBg;
        const wxColour kwPrimary = aDark ? wxColour( 116, 184, 255 ) : pal.accentBlue;
        const wxColour kwConstr  = aDark ? wxColour( 198, 146, 255 ) : pal.accentViolet;
        const wxColour numCol    = aDark ? wxColour( 112, 214, 152 ) : pal.accentGreen;
        const wxColour strCol    = aDark ? wxColour( 244, 174, 114 ) : pal.accentCopper;
        const wxColour comCol    = aDark ? wxColour( 120, 128, 142 ) : pal.textSecondary;
        const wxColour opCol     = aDark ? wxColour( 180, 188, 204 ) : pal.textToolbarIdle;

        wxFont monoFont( 10, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL );
        m_textEditor->StyleSetFont( wxSTC_STYLE_DEFAULT, monoFont );
        m_textEditor->StyleSetBackground( wxSTC_STYLE_DEFAULT, edBg );
        m_textEditor->StyleSetForeground( wxSTC_STYLE_DEFAULT, edFg );
        m_textEditor->StyleClearAll();

        m_textEditor->SetLexer( wxSTC_LEX_TCL );
        m_textEditor->SetKeyWords( 0,
                wxS( "version rule layer condition constraint severity disallow min opt max error warning ignore" ) );
        m_textEditor->SetKeyWords( 1,
                wxS( "clearance track_width connection_width annular_width via_diameter hole_clearance "
                     "hole_to_hole hole_size edge_clearance copper_edge_clearance creepage silk_clearance "
                     "courtyard_clearance diff_pair_gap diff_pair_uncoupled physical_clearance "
                     "physical_hole_clearance solder_mask_expansion thermal_relief_gap thermal_spoke_width "
                     "zone_connection text_height text_thickness assertion outer inner" ) );

        m_textEditor->StyleSetForeground( wxSTC_TCL_DEFAULT, edFg );
        m_textEditor->StyleSetForeground( wxSTC_TCL_IDENTIFIER, edFg );
        m_textEditor->StyleSetForeground( wxSTC_TCL_COMMENT, comCol );
        m_textEditor->StyleSetForeground( wxSTC_TCL_COMMENTLINE, comCol );
        m_textEditor->StyleSetForeground( wxSTC_TCL_COMMENT_BOX, comCol );
        m_textEditor->StyleSetForeground( wxSTC_TCL_BLOCK_COMMENT, comCol );
        m_textEditor->StyleSetForeground( wxSTC_TCL_NUMBER, numCol );
        m_textEditor->StyleSetForeground( wxSTC_TCL_IN_QUOTE, strCol );
        m_textEditor->StyleSetForeground( wxSTC_TCL_WORD_IN_QUOTE, strCol );
        m_textEditor->StyleSetForeground( wxSTC_TCL_OPERATOR, opCol );
        m_textEditor->StyleSetForeground( wxSTC_TCL_WORD, kwPrimary );
        m_textEditor->StyleSetBold( wxSTC_TCL_WORD, true );
        m_textEditor->StyleSetForeground( wxSTC_TCL_WORD2, kwConstr );
        m_textEditor->StyleSetBold( wxSTC_TCL_WORD2, true );

        m_textEditor->StyleSetBackground( wxSTC_STYLE_LINENUMBER, marginBg );
        m_textEditor->StyleSetForeground( wxSTC_STYLE_LINENUMBER, marginFg );
        m_textEditor->SetMarginBackground( 1, edBg );
        m_textEditor->SetCaretForeground( accent );
        m_textEditor->SetCaretLineVisible( true );
        m_textEditor->SetCaretLineBackground( caretLine );
        m_textEditor->SetSelBackground( true, selBg );
        m_textEditor->SetSelForeground( true, edFg );
        m_textEditor->Colourise( 0, -1 );
        syncMsw( m_textEditor );
    }

    (void)textMuted;
    if( m_visualStudioPane )
    {
        LixteenApplyRecursiveDialogTheme( m_visualStudioPane, false );
        if( m_visualRulesGrid )
        {
            m_visualRulesGrid->SetDefaultCellBackgroundColour( cardBg );
            m_visualRulesGrid->SetDefaultCellTextColour( textMain );
            m_visualRulesGrid->SetLabelBackgroundColour( pal.subBarBg );
            m_visualRulesGrid->SetLabelTextColour( textMain );
            m_visualRulesGrid->SetGridLineColour( hairline );
        }
        if( m_simResultGrid )
        {
            m_simResultGrid->SetDefaultCellBackgroundColour( cardBg );
            m_simResultGrid->SetDefaultCellTextColour( textMain );
            m_simResultGrid->SetLabelBackgroundColour( pal.subBarBg );
            m_simResultGrid->SetLabelTextColour( textMain );
            m_simResultGrid->SetGridLineColour( hairline );
        }
        if( m_visAddRuleBtn )
        {
            m_visAddRuleBtn->SetName( wxS( "LixteenPrimaryBtn" ) );
            m_visAddRuleBtn->SetBackgroundColour( accent );
            m_visAddRuleBtn->SetForegroundColour( *wxWHITE );
            syncMsw( m_visAddRuleBtn );
        }
        if( m_simRunBtn )
        {
            m_simRunBtn->SetName( wxS( "LixteenPrimaryBtn" ) );
            m_simRunBtn->SetBackgroundColour( accent );
            m_simRunBtn->SetForegroundColour( *wxWHITE );
            syncMsw( m_simRunBtn );
        }
        if( m_areaGenerateBtn )
        {
            m_areaGenerateBtn->SetName( wxS( "LixteenPrimaryBtn" ) );
            m_areaGenerateBtn->SetBackgroundColour( accent );
            m_areaGenerateBtn->SetForegroundColour( *wxWHITE );
            syncMsw( m_areaGenerateBtn );
        }
    }
    if( m_studioModeBar )
    {
        LixteenApplyRecursiveDialogTheme( m_studioModeBar, false );
        SwitchStudioView( m_visualMode );
        SwitchBottomToolTabIndex( m_bottomToolTabIdx );
    }
    refreshVisualRuleGrid();
    Refresh();
}


void PANEL_SETUP_RULES::RefreshBoardContextChoices()
{
    if( !m_frame || !m_builderTargetA || !m_builderTargetB )
        return;

    const wxString prevA = m_builderTargetA->GetValue();
    const wxString prevB = m_builderTargetB->GetValue();

    m_builderTargetA->Clear();
    m_builderTargetA->Append( wxS( "Default" ) );

    if( !m_frame->Prj().IsNullProject() )
    {
        if( std::shared_ptr<NET_SETTINGS> ns = m_frame->Prj().GetProjectFile().NetSettings() )
        {
            for( const auto& [name, nc] : ns->GetNetclasses() )
            {
                if( nc && !name.IsEmpty() && name != NETCLASS::Default )
                    m_builderTargetA->Append( name );
            }
        }
    }

    m_builderTargetA->Append( wxS( "Power" ) );
    m_builderTargetA->Append( wxS( "U1" ) );
    m_builderTargetA->SetValue( prevA.IsEmpty() ? wxString( wxS( "Default" ) ) : prevA );

    const int tplIdx = m_builderTemplateChoice ? m_builderTemplateChoice->GetSelection() : 0;
    updateBuilderUiForTemplate( tplIdx );

    if( !prevB.IsEmpty() )
        m_builderTargetB->SetValue( prevB );

    populateVisualScopeChoices();
}


void PANEL_SETUP_RULES::updateBuilderUiForTemplate( int aTplIdx )
{
    if( !m_builderTargetALabel || !m_builderTargetBLabel || !m_builderVal1Label || !m_builderVal2Label )
        return;

    m_builderTargetB->Clear();
    auto fillNetclasses = [this]()
    {
        m_builderTargetB->Append( wxS( "Default" ) );
        if( m_frame && !m_frame->Prj().IsNullProject() )
        {
            if( std::shared_ptr<NET_SETTINGS> ns = m_frame->Prj().GetProjectFile().NetSettings() )
            {
                for( const auto& [name, nc] : ns->GetNetclasses() )
                {
                    if( nc && !name.IsEmpty() && name != NETCLASS::Default )
                        m_builderTargetB->Append( name );
                }
            }
        }
    };

    switch( aTplIdx )
    {
    case 0: // 网络类专属间距与线宽
        m_builderTargetALabel->SetLabel( _( "目标网络类:" ) );
        m_builderTargetBLabel->SetLabel( _( "限定铜层:" ) );
        m_builderTargetB->Append( _( "全部铜层" ) );
        m_builderTargetB->Append( wxS( "outer" ) );
        m_builderTargetB->Append( wxS( "inner" ) );
        m_builderTargetB->SetSelection( 0 );
        m_builderVal1Label->SetLabel( _( "最小间距(mm):" ) );
        m_builderVal2Label->SetLabel( _( "最小线宽(mm):" ) );
        m_builderVal2Label->Show( true );
        m_builderVal2->Show( true );
        break;
    case 1: // 两组网络类间高压隔离
        m_builderTargetALabel->SetLabel( _( "网络类 A:" ) );
        m_builderTargetBLabel->SetLabel( _( "网络类 B:" ) );
        fillNetclasses();
        m_builderTargetB->SetSelection( 0 );
        m_builderVal1Label->SetLabel( _( "安全间距(mm):" ) );
        m_builderVal2Label->SetLabel( _( "备用参数(无):" ) );
        m_builderVal2Label->Show( false );
        m_builderVal2->Show( false );
        break;
    case 2: // 指定铜层走线线宽
        m_builderTargetALabel->SetLabel( _( "网络类(可选):" ) );
        m_builderTargetBLabel->SetLabel( _( "目标铜层:" ) );
        m_builderTargetB->Append( wxS( "outer" ) );
        m_builderTargetB->Append( wxS( "inner" ) );
        if( BOARD* b = m_frame ? m_frame->GetBoard() : nullptr )
        {
            LSET cuLayers = b->GetEnabledLayers() & LSET::AllCuMask();
            for( PCB_LAYER_ID lid : cuLayers.Seq() )
                m_builderTargetB->Append( b->GetLayerName( lid ) );
        }
        m_builderTargetB->SetSelection( 0 );
        m_builderVal1Label->SetLabel( _( "最小线宽(mm):" ) );
        m_builderVal2Label->SetLabel( _( "推荐线宽(mm):" ) );
        m_builderVal2Label->Show( true );
        m_builderVal2->Show( true );
        break;
    case 3: // BGA/指定器件扇出豁免
        m_builderTargetALabel->SetLabel( _( "器件位号:" ) );
        m_builderTargetBLabel->SetLabel( _( "限定铜层:" ) );
        m_builderTargetB->Append( _( "全部铜层" ) );
        m_builderTargetB->Append( wxS( "outer" ) );
        m_builderTargetB->SetSelection( 0 );
        m_builderVal1Label->SetLabel( _( "最小线宽(mm):" ) );
        m_builderVal2Label->SetLabel( _( "局部间距(mm):" ) );
        m_builderVal2Label->Show( true );
        m_builderVal2->Show( true );
        break;
    case 4: // 高速差分对线宽与间距
        m_builderTargetALabel->SetLabel( _( "差分网络类:" ) );
        m_builderTargetBLabel->SetLabel( _( "限定铜层:" ) );
        m_builderTargetB->Append( _( "全部铜层" ) );
        m_builderTargetB->Append( wxS( "outer" ) );
        m_builderTargetB->Append( wxS( "inner" ) );
        m_builderTargetB->SetSelection( 0 );
        m_builderVal1Label->SetLabel( _( "差分对间距(mm):" ) );
        m_builderVal2Label->SetLabel( _( "单线宽(mm):" ) );
        m_builderVal2Label->Show( true );
        m_builderVal2->Show( true );
        break;
    case 5: // 过孔与孔到铜专项间距
        m_builderTargetALabel->SetLabel( _( "目标网络类:" ) );
        m_builderTargetBLabel->SetLabel( _( "限定铜层:" ) );
        m_builderTargetB->Append( _( "全部铜层" ) );
        m_builderTargetB->SetSelection( 0 );
        m_builderVal1Label->SetLabel( _( "最小过孔外径(mm):" ) );
        m_builderVal2Label->SetLabel( _( "孔到铜间距(mm):" ) );
        m_builderVal2Label->Show( true );
        m_builderVal2->Show( true );
        break;
    case 6: // 高压爬电安全间隔
        m_builderTargetALabel->SetLabel( _( "高压网络类 A:" ) );
        m_builderTargetBLabel->SetLabel( _( "低压网络类 B:" ) );
        fillNetclasses();
        m_builderTargetB->SetSelection( 0 );
        m_builderVal1Label->SetLabel( _( "爬电距离(mm):" ) );
        m_builderVal2Label->SetLabel( _( "备用参数(无):" ) );
        m_builderVal2Label->Show( false );
        m_builderVal2->Show( false );
        break;
    default: // 区域禁布与限孔
        m_builderTargetALabel->SetLabel( _( "禁止规则区域名:" ) );
        m_builderTargetBLabel->SetLabel( _( "限定铜层:" ) );
        m_builderTargetB->Append( _( "全部铜层" ) );
        m_builderTargetB->Append( wxS( "outer" ) );
        m_builderTargetB->Append( wxS( "inner" ) );
        m_builderTargetB->SetSelection( 0 );
        m_builderVal1Label->SetLabel( _( "备用间距(mm):" ) );
        m_builderVal2Label->SetLabel( _( "备用参数(无):" ) );
        m_builderVal2Label->Show( false );
        m_builderVal2->Show( false );
        break;
    }

    if( m_builderCard )
        m_builderCard->Layout();
}


void PANEL_SETUP_RULES::OnBuilderTemplateChanged( wxCommandEvent& )
{
    if( m_builderTemplateChoice )
        updateBuilderUiForTemplate( m_builderTemplateChoice->GetSelection() );
}


void PANEL_SETUP_RULES::OnBuilderInsertClick( wxCommandEvent& )
{
    if( !m_builderTemplateChoice )
        return;

    InsertRuleFromTemplate( m_builderTemplateChoice->GetSelection(),
                            m_builderRuleName->GetValue(),
                            m_builderTargetA->GetValue(),
                            m_builderTargetB->GetValue(),
                            m_builderVal1->GetValue(),
                            m_builderVal2->GetValue() );
}


bool PANEL_SETUP_RULES::InsertRuleFromTemplate( int aTemplateIdx, const wxString& aRuleName,
                                                const wxString& aTargetA, const wxString& aTargetBOrLayer,
                                                const wxString& aVal1Mm, const wxString& aVal2Mm )
{
    if( !m_textEditor )
        return false;

    wxString ruleName = aRuleName;
    ruleName.Trim( true ).Trim( false );
    ruleName.Replace( wxT( "\"" ), wxT( "'" ) );
    if( ruleName.IsEmpty() )
        ruleName = wxS( "CustomRule" );

    wxString targetA = aTargetA;
    targetA.Trim( true ).Trim( false );
    targetA.Replace( wxT( "'" ), wxEmptyString );
    if( targetA.IsEmpty() )
        targetA = wxS( "Default" );

    wxString targetB = aTargetBOrLayer;
    targetB.Trim( true ).Trim( false );
    targetB.Replace( wxT( "'" ), wxEmptyString );
    if( targetB.IsEmpty() )
        targetB = wxS( "Default" );

    wxString v1 = aVal1Mm;
    v1.Trim( true ).Trim( false );
    if( v1.IsEmpty() )
        v1 = wxS( "0.20" );

    wxString v2 = aVal2Mm;
    v2.Trim( true ).Trim( false );
    if( v2.IsEmpty() )
        v2 = wxS( "0.25" );

    const bool hasExplicitLayer = !targetB.IsEmpty() && targetB != _( "全部铜层" )
                                  && targetB != wxS( "全部铜层" ) && targetB != wxS( "*" );
    wxString layerLine;
    if( hasExplicitLayer )
    {
        if( targetB == wxS( "outer" ) || targetB == wxS( "inner" ) )
            layerLine = wxString::Format( wxS( "    (layer %s)\n" ), targetB );
        else
            layerLine = wxString::Format( wxS( "    (layer \"%s\")\n" ), targetB );
    }

    wxString block;
    switch( aTemplateIdx )
    {
    case 0: // 网络类专属间距与线宽
        block = wxString::Format(
                wxS( "(rule \"%s\"\n%s    (constraint clearance (min %smm))\n    (constraint track_width (min %smm))\n    (condition \"A.hasNetclass('%s')\"))" ),
                ruleName, layerLine, v1, v2, targetA );
        break;
    case 1: // 两组网络类间高压隔离
        block = wxString::Format(
                wxS( "(rule \"%s\"\n    (constraint clearance (min %smm))\n    (condition \"A.hasNetclass('%s') && B.hasNetclass('%s')\"))" ),
                ruleName, v1, targetA, targetB );
        break;
    case 2: // 指定铜层走线线宽
        block = wxString::Format(
                wxS( "(rule \"%s\"\n%s    (constraint track_width (min %smm) (opt %smm))\n    (condition \"A.hasNetclass('%s')\"))" ),
                ruleName, layerLine, v1, v2, targetA );
        break;
    case 3: // BGA / 指定器件扇出豁免
        block = wxString::Format(
                wxS( "(rule \"%s\"\n%s    (constraint track_width (min %smm))\n    (constraint clearance (min %smm))\n    (condition \"A.intersectsCourtyard('%s')\"))" ),
                ruleName, layerLine, v1, v2, targetA );
        break;
    case 4: // 高速差分对线宽与间距
        block = wxString::Format(
                wxS( "(rule \"%s\"\n%s    (constraint diff_pair_gap (opt %smm))\n    (constraint track_width (opt %smm))\n    (condition \"A.hasNetclass('%s')\"))" ),
                ruleName, layerLine, v1, v2, targetA );
        break;
    case 5: // 过孔外径与孔到铜专项间距
        block = wxString::Format(
                wxS( "(rule \"%s\"\n%s    (constraint via_diameter (min %smm))\n    (constraint hole_clearance (min %smm))\n    (condition \"A.hasNetclass('%s')\"))" ),
                ruleName, layerLine, v1, v2, targetA );
        break;
    case 6: // 高压爬电安全间隔
        block = wxString::Format(
                wxS( "(rule \"%s\"\n    (constraint creepage (min %smm))\n    (condition \"A.hasNetclass('%s') && B.hasNetclass('%s')\"))" ),
                ruleName, v1, targetA, targetB );
        break;
    default: // 区域禁布与限孔
        block = wxString::Format(
                wxS( "(rule \"%s\"\n%s    (constraint disallow via track)\n    (condition \"A.insideArea('%s')\"))" ),
                ruleName, layerLine, targetA );
        break;
    }

    wxString current = m_textEditor->GetText();
    if( current.Find( wxS( "(version" ) ) == wxNOT_FOUND )
        current = wxS( "(version 1)\n\n" ) + current;

    if( !current.IsEmpty() && !current.EndsWith( wxT( "\n" ) ) )
        current << wxT( "\n" );
    if( !current.EndsWith( wxT( "\n\n" ) ) )
        current << wxT( "\n" );

    current << block << wxT( "\n" );
    m_textEditor->SetText( current );
    m_textEditor->GotoPos( m_textEditor->GetTextLength() );
    m_textEditor->Colourise( 0, -1 );

    syncDocumentFromEditor();
    return CompileRulesNow();
}


void PANEL_SETUP_RULES::checkPlausibility( const std::vector<std::shared_ptr<DRC_RULE>>& aRules )
{
    BOARD*                 board = m_frame->GetBoard();
    BOARD_DESIGN_SETTINGS& bds = board->GetDesignSettings();
    LSET                   enabledLayers = board->GetEnabledLayers();

    // Key by (condition, layerSource) so rules with different layer scopes are considered distinct
    std::map<std::pair<wxString, wxString>, wxString> seenConditions;
    std::regex netclassPattern( "NetClass\\s*[!=]=\\s*'\"?([^\"\\s')]+)'\"?" );
    std::regex hasNetclassPattern( "hasNetclass\\s*\\(\\s*['\"]([^'\"]+)['\"]\\s*\\)" );

    for( const auto& rule : aRules )
    {
        wxString condition;

        if( rule->m_Condition )
            condition = rule->m_Condition->GetExpression();

        condition.Trim( true ).Trim( false );

        auto key = std::make_pair( condition, rule->m_LayerSource );

        if( seenConditions.count( key ) )
        {
            m_errorsReport->Report( wxString::Format( _( "Rules '%s' and '%s' share the same condition." ),
                                                      rule->m_Name,
                                                      seenConditions[key] ),
                                    RPT_SEVERITY_WARNING );
        }
        else
        {
            seenConditions[key] = rule->m_Name;
        }

        std::string condUtf8 = condition.ToStdString();
        auto checkNetclassMatches = [&]( const std::regex& aPat )
        {
            std::sregex_iterator it( condUtf8.begin(), condUtf8.end(), aPat );
            std::sregex_iterator end;
            for( ; it != end; ++it )
            {
                wxString ncName = wxString::FromUTF8( ( *it )[1].str() );
                const bool knownNc = ncName.IsSameAs( NETCLASS::Default, false )
                                     || ( bds.m_NetSettings && bds.m_NetSettings->HasNetclass( ncName ) );
                if( !knownNc )
                {
                    m_errorsReport->Report( wxString::Format( _( "Rule '%s' references undefined netclass '%s'." ),
                                                              rule->m_Name,
                                                              ncName ),
                                            RPT_SEVERITY_WARNING );
                }
            }
        };
        checkNetclassMatches( netclassPattern );
        checkNetclassMatches( hasNetclassPattern );

        for( const DRC_CONSTRAINT& c : rule->m_Constraints )
        {
            const MINOPTMAX<int>& val = c.GetValue();
            if( val.HasMin() && val.HasMax() && val.Min() > val.Max() )
            {
                m_errorsReport->Report( wxString::Format( _( "规则 '%s' 存在矛盾上下限约束（min > max），请修正。" ),
                                                          rule->m_Name ),
                                        RPT_SEVERITY_WARNING );
            }
            else if( val.HasMin() && val.HasOpt() && val.Min() > val.Opt() )
            {
                m_errorsReport->Report( wxString::Format( _( "规则 '%s' 的最小值大于推荐值（min > opt），请检查。" ),
                                                          rule->m_Name ),
                                        RPT_SEVERITY_WARNING );
            }
            else if( val.HasOpt() && val.HasMax() && val.Opt() > val.Max() )
            {
                m_errorsReport->Report( wxString::Format( _( "规则 '%s' 的推荐值大于最大值（opt > max），请检查。" ),
                                                          rule->m_Name ),
                                        RPT_SEVERITY_WARNING );
            }
        }

        const bool isInner = rule->m_LayerSource.IsSameAs( wxT( "'inner'" ), false );
        const bool isOuter = rule->m_LayerSource.IsSameAs( wxT( "'outer'" ), false );

        if( !rule->m_LayerSource.IsEmpty() && !isInner && !isOuter )
        {
            LSET invalid = rule->m_LayerCondition & ~enabledLayers;

            if( invalid.any() )
            {
                wxString badLayers;

                for( PCB_LAYER_ID layer : invalid.Seq() )
                {
                    if( !badLayers.IsEmpty() )
                        badLayers += ", ";

                    badLayers += board->GetLayerName( layer );
                }

                m_errorsReport->Report( wxString::Format( _( "Rule '%s' references undefined layer(s): %s." ),
                                                          rule->m_Name,
                                                          badLayers ),
                                        RPT_SEVERITY_WARNING );
            }
        }
    }
}


void PANEL_SETUP_RULES::OnErrorLinkClicked( wxHtmlLinkEvent& event )
{
    wxString      link = event.GetLinkInfo().GetHref();
    wxArrayString parts;
    long          line = 0, offset = 0;

    wxStringSplit( link, parts, ':' );

    if( parts.size() > 1 )
    {
        parts[0].ToLong( &line );
        parts[1].ToLong( &offset );
    }

    int pos = m_textEditor->PositionFromLine( line - 1 ) + ( offset - 1 );

    m_textEditor->GotoPos( pos );

    m_textEditor->SetFocus();
}


bool PANEL_SETUP_RULES::TransferDataToWindow()
{
    m_textEditor->ClearAll();
    wxFileName rulesFile( wxString( lixteen::pcb::DrcDraftPath( m_frame->GetDesignRulesPath().ToStdWstring() ).wstring() ) );

    if( rulesFile.FileExists() )
    {
        // Read the actual UTF-8 bytes. wxTextFile splits mixed CR/CRLF
        // sequences into extra empty lines, making an unchanged block dirty.
        std::ifstream input( std::filesystem::path( rulesFile.GetFullPath().ToStdWstring() ),
                             std::ios::binary );
        if( !input )
            return false;
        const std::string raw{ std::istreambuf_iterator<char>( input ),
                               std::istreambuf_iterator<char>() };
        const wxString text = wxString::FromUTF8( raw );
        if( input.bad() || text.ToStdString( wxConvUTF8 ) != raw )
            return false;
        m_textEditor->SetText( text );
        m_textEditor->EmptyUndoBuffer();
        wxCommandEvent dummy;
        OnCompile( dummy );
    }
    else
    {
        m_textEditor->AddText( wxT( "(version 1)\n" ) );
    }

    m_textEditor->Colourise( 0, -1 );
    m_originalText = m_textEditor->GetText();

    if( m_frame->Prj().IsNullProject() )
    {
        m_textEditor->ClearAll();
        m_textEditor->AddText( _( "Design rules cannot be added without a project" ) );
        m_textEditor->Disable();
    }

    populateVisualScopeChoices();
    syncDocumentFromEditor();
    return true;
}


bool PANEL_SETUP_RULES::TransferDataFromWindow()
{
    if( m_frame->Prj().IsNullProject() )
        return true;

    // If this page made no edit, the shared draft already contains all other
    // pages' changes. Do not normalize its CRLFs or reinsert managed blocks.
    if( m_originalText == m_textEditor->GetText() )
        return true;

    // Preserve any managed blocks freshly updated by Constraints / ClassMatrix / xSignal panels in this dialog session
    SyncManagedBlocksFromDisk();

    if( m_originalText == m_textEditor->GetText() )
        return true;

    wxString rulesFilepath = wxString( lixteen::pcb::DrcDraftPath( m_frame->GetDesignRulesPath().ToStdWstring() ).wstring() );

    const wxString text = m_textEditor->GetText();
    try
    {
        std::vector<std::shared_ptr<DRC_RULE>> rules;
        DRC_RULES_PARSER parser( m_frame->GetBoard()->ConvertCrossReferencesToKIIDs( text ),
                                 _( "DRC rules" ) );
        parser.Parse( rules, nullptr );
    }
    catch( const PARSE_ERROR& )
    {
        return false;
    }
    const std::string utf8 = text.ToStdString( wxConvUTF8 );
    wxTempFile file( rulesFilepath );
    return file.IsOpened() && file.Write( utf8.data(), utf8.size() ) && file.Commit();
}


void PANEL_SETUP_RULES::OnSyntaxHelp( wxHyperlinkEvent& aEvent )
{
    if( m_helpWindow )
    {
        m_helpWindow->ShowModeless();
        return;
    }
    std::vector<wxString> msg;
    msg.clear();

    wxString t =
#include "dialogs/panel_setup_rules_help_1clauses.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_2constraints.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_3items.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_4severity_names.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_5examples.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_6notes.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_7properties.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_8expression_functions.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_9more_examples.h"
            ;
    msg.emplace_back( t );
    t =
#include "dialogs/panel_setup_rules_help_10documentation.h"
            ;
    msg.emplace_back( t );

    wxString msg_txt = wxEmptyString;

    for( wxString i : msg )
        msg_txt << wxGetTranslation( i );

#ifdef __WXMAC__
    msg_txt.Replace( wxT( "Ctrl+" ), wxT( "Cmd+" ) );
#endif
    const wxString& msGg_txt = msg_txt;

    m_helpWindow = new HTML_MESSAGE_BOX( nullptr, _( "Syntax Help" ) );
    m_helpWindow->SetDialogSizeInDU( 420, 320 );

    wxString html_txt = wxEmptyString;
    ConvertMarkdown2Html( msGg_txt, html_txt );

    html_txt.Replace( wxS( "<td" ), wxS( "<td valign=top" ) );
    m_helpWindow->AddHTML_Text( html_txt );

    m_helpWindow->ShowModeless();
}


void PANEL_SETUP_RULES::ImportSettingsFrom( BOARD* aBoard )
{
    if( !m_frame->Prj().IsNullProject() )
    {
        wxFileName relFile = aBoard->GetFileName();
        relFile.SetExt( FILEEXT::DesignRulesFileExtension );

        wxFileName absFile( aBoard->GetProject()->AbsolutePath( relFile.GetFullName() ) );

        if( absFile.FileExists() )
        {
            wxTextFile file( absFile.GetFullPath() );

            if( file.Open() )
            {
                m_textEditor->ClearAll();

                for ( wxString str = file.GetFirstLine(); !file.Eof(); str = file.GetNextLine() )
                {
                    ConvertSmartQuotesAndDashes( &str );
                    m_textEditor->AddText( str << '\n' );
                }

                m_textEditor->EmptyUndoBuffer();

                wxCommandEvent dummy;
                OnCompile( dummy );
                syncDocumentFromEditor();
            }
        }
    }
}

// =============================================================================
// Lixteen EDA P0 Unified Visual Rule Tree, Priority, Scope Builder & Conflict Simulator
// =============================================================================
namespace
{

class StudioRoundedCard : public wxPanel
{
public:
    explicit StudioRoundedCard( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxTAB_TRAVERSAL | wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE,
                     wxS( "LixteenMacCard" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &StudioRoundedCard::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.chromeBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                  std::max( 2.0, sz.y - 1.0 ), FromDIP( 10 ) );
    }
};

static void SizeRuleStudioBtn( wxButton* aBtn, int aMinDipW )
{
    if( !aBtn )
        return;
    const int    tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
    const wxSize sz( std::max( aBtn->FromDIP( aMinDipW ), tw + aBtn->FromDIP( 22 ) ),
                     aBtn->FromDIP( 26 ) );
    aBtn->SetMinSize( sz );
    aBtn->SetSize( sz );
}

static std::string ReadDruFileUtf8( const wxString& aPath )
{
    if( aPath.IsEmpty() || !wxFileName::FileExists( aPath ) )
        return {};
    std::ifstream ifs( std::filesystem::path( aPath.ToStdWstring() ), std::ios::binary );
    if( !ifs.is_open() )
        return {};
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

} // namespace


class PANEL_SETUP_RULES::RulePriorityDiagramPanel : public wxPanel
{
public:
    explicit RulePriorityDiagramPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 540 ), FromDIP( 88 ) ) );
        Bind( wxEVT_PAINT, &RulePriorityDiagramPanel::onPaint, this );
    }

    void SetStats( size_t aEnabledUser, size_t aTotalUser, size_t aManaged )
    {
        m_enabledUser = aEnabledUser;
        m_totalUser   = aTotalUser;
        m_managed     = aManaged;
        Refresh( false );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.cardBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        const double padX = FromDIP( 10 );
        const double padY = FromDIP( 6 );
        const double w    = std::max( 200.0, static_cast<double>( sz.x ) - padX * 2.0 );
        const double h    = std::max( 72.0, static_cast<double>( sz.y ) - padY * 2.0 );

        const wxColour canvasBg = pal.dark ? wxColour( 26, 31, 40 ) : wxColour( 245, 248, 252 );
        gc->SetBrush( gc->CreateBrush( wxBrush( canvasBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( padX, padY, w, h, FromDIP( 8 ) );

        wxFont boldF = GetFont();
        boldF.SetPointSize( std::max( 8, boldF.GetPointSize() ) );
        boldF.SetWeight( wxFONTWEIGHT_BOLD );
        wxFont smallF = GetFont();
        smallF.SetPointSize( std::max( 8, smallF.GetPointSize() - 1 ) );

        // Draw 3-tier priority cascade left -> right with clean non-overlapping widths
        const double bx   = padX + FromDIP( 12 );
        const double by   = padY + FromDIP( 14 );
        const double boxW = FromDIP( 126 );
        const double boxH = FromDIP( 44 );
        const double gap  = FromDIP( 18 );

        struct Tier { wxString tag; wxString sub; wxColour edge; wxColour fill; };
        const Tier tiers[3] = {
            { _( "P1 最高优先级" ), _( "高压 / BGA 覆盖" ),
              pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 ),
              pal.dark ? wxColour( 28, 54, 42 ) : wxColour( 232, 250, 238 ) },
            { _( "P2~Pn 次级规则" ), _( "差分 3W / 类矩阵" ),
              pal.accentBlue,
              pal.dark ? wxColour( 30, 46, 72 ) : wxColour( 235, 243, 255 ) },
            { _( "默认板设置兜底" ), _( "全局矩阵 / 网络类" ),
              pal.textSecondary,
              pal.cardBg }
        };

        for( int i = 0; i < 3; ++i )
        {
            const double x = bx + i * ( boxW + gap );
            gc->SetBrush( gc->CreateBrush( wxBrush( tiers[i].fill ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( tiers[i].edge, i == 0 ? 1.8 : 1.2 ) ) );
            gc->DrawRoundedRectangle( x, by, boxW, boxH, FromDIP( 6 ) );

            double tw = 0, th = 0;
            gc->SetFont( boldF, tiers[i].edge );
            gc->GetTextExtent( tiers[i].tag, &tw, &th );
            gc->DrawText( tiers[i].tag, x + ( boxW - tw ) * 0.5, by + FromDIP( 6 ) );

            gc->SetFont( smallF, pal.textSecondary );
            gc->GetTextExtent( tiers[i].sub, &tw, &th );
            gc->DrawText( tiers[i].sub, x + ( boxW - tw ) * 0.5, by + FromDIP( 25 ) );

            if( i < 2 )
            {
                const double ax1 = x + boxW + FromDIP( 2 );
                const double ax2 = x + boxW + gap - FromDIP( 2 );
                const double ay  = by + boxH * 0.5;
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.textSecondary, 1.4 ) ) );
                gc->StrokeLine( ax1, ay, ax2, ay );
                gc->StrokeLine( ax2, ay, ax2 - FromDIP( 4 ), ay - FromDIP( 3 ) );
                gc->StrokeLine( ax2, ay, ax2 - FromDIP( 4 ), ay + FromDIP( 3 ) );
            }
        }

        // Right summary explanation separated cleanly by subtle vertical hairline
        const double divX = bx + 3 * boxW + 2 * gap + FromDIP( 12 );
        const double rx   = divX + FromDIP( 12 );
        if( padX + w - rx > FromDIP( 150 ) )
        {
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->StrokeLine( divX, by + FromDIP( 2 ), divX, by + boxH - FromDIP( 2 ) );

            gc->SetFont( boldF, pal.textPrimary );
            gc->DrawText( _( "匹配原则：自上而下命中即胜出" ), rx, by + FromDIP( 4 ) );
            gc->SetFont( smallF, pal.textSecondary );
            gc->DrawText( wxString::Format(
                    _( "当前统计：自定义 %zu/%zu 条启用 · 托管 %zu 条" ),
                    m_enabledUser, m_totalUser, m_managed ),
                    rx, by + FromDIP( 25 ) );
        }
    }

    size_t m_enabledUser = 0;
    size_t m_totalUser   = 0;
    size_t m_managed     = 0;
};


bool PANEL_SETUP_RULES::isImperial() const
{
    return m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
}


void PANEL_SETUP_RULES::buildVisualRuleStudioUi()
{
    wxSizer* rootSizer = GetSizer();
    if( !rootSizer )
        return;

    // -------------------------------------------------------------------------
    // Top Studio Mode Bar (Visual Rule Tree <-> Raw .kicad_dru Source)
    // -------------------------------------------------------------------------
    m_studioModeBar = new StudioRoundedCard( this );
    wxBoxSizer* modeRow = new wxBoxSizer( wxHORIZONTAL );

    m_btnViewVisual   = new wxButton( m_studioModeBar, wxID_ANY, _( "可视化规则树与优先级 (推荐)" ) );
    m_btnViewSource   = new wxButton( m_studioModeBar, wxID_ANY, _( "规则源码视图" ) );
    m_btnQuickCompile = new wxButton( m_studioModeBar, wxID_ANY, _( "校验全部规则" ) );
    SizeRuleStudioBtn( m_btnViewVisual, 186 );
    SizeRuleStudioBtn( m_btnViewSource, 146 );
    SizeRuleStudioBtn( m_btnQuickCompile, 110 );

    m_studioStatusBadge = new wxStaticText( m_studioModeBar, wxID_ANY, _( "✓ 规则引擎就绪" ) );
    wxFont badgeF = m_studioStatusBadge->GetFont();
    badgeF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    m_studioStatusBadge->SetFont( badgeF );

    modeRow->Add( m_btnViewVisual, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    modeRow->Add( m_btnViewSource, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );
    modeRow->Add( m_studioStatusBadge, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    modeRow->Add( m_btnQuickCompile, 0, wxALIGN_CENTER_VERTICAL );

    wxBoxSizer* modePad = new wxBoxSizer( wxVERTICAL );
    modePad->Add( modeRow, 0, wxEXPAND | wxALL, FromDIP( 8 ) );
    m_studioModeBar->SetSizer( modePad );

    // -------------------------------------------------------------------------
    // Visual Rule Studio Container
    // -------------------------------------------------------------------------
    m_visualStudioPane = new wxPanel( this, wxID_ANY );
    wxBoxSizer* visV = new wxBoxSizer( wxVERTICAL );

    // Band 1: Vector Priority & Scope Illustration Card
    StudioRoundedCard* diagCard = new StudioRoundedCard( m_visualStudioPane );
    wxBoxSizer* diagS = new wxBoxSizer( wxVERTICAL );
    m_priorityDiagram = new RulePriorityDiagramPanel( diagCard );
    diagS->Add( m_priorityDiagram, 0, wxEXPAND | wxALL, FromDIP( 4 ) );
    diagCard->SetSizer( diagS );
    visV->Add( diagCard, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    // Band 2: Unified Priority Rule List Card
    StudioRoundedCard* listCard = new StudioRoundedCard( m_visualStudioPane );
    wxBoxSizer* listV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* actRow = new wxBoxSizer( wxHORIZONTAL );
    m_btnRuleToggle    = new wxButton( listCard, wxID_ANY, _( "启用 / 暂停" ) );
    m_btnRuleMoveUp    = new wxButton( listCard, wxID_ANY, _( "↑ 提高优先" ) );
    m_btnRuleMoveDown  = new wxButton( listCard, wxID_ANY, _( "↓ 降低优先" ) );
    m_btnRuleDuplicate = new wxButton( listCard, wxID_ANY, _( "复制" ) );
    m_btnRuleDelete    = new wxButton( listCard, wxID_ANY, _( "删除" ) );
    m_btnRuleHighlight = new wxButton( listCard, wxID_ANY, _( "画布高亮命中" ) );
    SizeRuleStudioBtn( m_btnRuleToggle, 94 );
    SizeRuleStudioBtn( m_btnRuleMoveUp, 92 );
    SizeRuleStudioBtn( m_btnRuleMoveDown, 92 );
    SizeRuleStudioBtn( m_btnRuleDuplicate, 64 );
    SizeRuleStudioBtn( m_btnRuleDelete, 64 );
    SizeRuleStudioBtn( m_btnRuleHighlight, 108 );

    m_cbShowManaged = new wxCheckBox( listCard, wxID_ANY, _( "显示矩阵/xSignal 托管规则" ) );
    m_cbShowManaged->SetValue( true );

    actRow->Add( m_btnRuleToggle, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );
    actRow->Add( m_btnRuleMoveUp, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );
    actRow->Add( m_btnRuleMoveDown, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );
    actRow->Add( m_btnRuleDuplicate, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );
    actRow->Add( m_btnRuleDelete, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );
    actRow->Add( m_btnRuleHighlight, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    actRow->AddStretchSpacer( 1 );
    actRow->Add( m_cbShowManaged, 0, wxALIGN_CENTER_VERTICAL );
    listV->Add( actRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

    m_visualRulesGrid = new wxGrid( listCard, wxID_ANY );
    m_visualRulesGrid->CreateGrid( 0, 6 );
    m_visualRulesGrid->SetRowLabelSize( 0 );
    m_visualRulesGrid->SetColLabelSize( FromDIP( 25 ) );
    m_visualRulesGrid->SetDefaultRowSize( FromDIP( 25 ), true );
    m_visualRulesGrid->EnableEditing( false );
    m_visualRulesGrid->SetSelectionMode( wxGrid::wxGridSelectRows );
    m_visualRulesGrid->SetMinSize( wxSize( -1, FromDIP( 155 ) ) );

    m_visualRulesGrid->SetColLabelValue( 0, _( "优先级" ) );
    m_visualRulesGrid->SetColLabelValue( 1, _( "状态" ) );
    m_visualRulesGrid->SetColLabelValue( 2, _( "规则名称" ) );
    m_visualRulesGrid->SetColLabelValue( 3, _( "约束类型与阈值" ) );
    m_visualRulesGrid->SetColLabelValue( 4, _( "适用范围 (对象 A × B)" ) );
    m_visualRulesGrid->SetColLabelValue( 5, _( "板层 / 来源" ) );

    m_visualRulesGrid->SetColSize( 0, FromDIP( 58 ) );
    m_visualRulesGrid->SetColSize( 1, FromDIP( 62 ) );
    m_visualRulesGrid->SetColSize( 2, FromDIP( 198 ) );
    m_visualRulesGrid->SetColSize( 3, FromDIP( 134 ) );
    m_visualRulesGrid->SetColSize( 4, FromDIP( 272 ) );
    m_visualRulesGrid->SetColSize( 5, FromDIP( 136 ) );

    listV->Add( m_visualRulesGrid, 1, wxEXPAND | wxALL, FromDIP( 8 ) );
    listCard->SetSizer( listV );
    visV->Add( listCard, 1, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    // Band 3: Bottom Switchable Tool Card (No-Code Builder <-> Conflict Simulator)
    StudioRoundedCard* toolCard = new StudioRoundedCard( m_visualStudioPane );
    wxBoxSizer* toolV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* subTabRow = new wxBoxSizer( wxHORIZONTAL );
    m_btnSubBuilder    = new wxButton( toolCard, wxID_ANY, _( "+ 无代码新建 / 编辑规则" ) );
    m_btnSubConflict   = new wxButton( toolCard, wxID_ANY, _( "「哪条规则生效？」冲突试算器" ) );
    m_btnSubAreaWizard = new wxButton( toolCard, wxID_ANY, _( "局部区域规则向导" ) );
    SizeRuleStudioBtn( m_btnSubBuilder, 198 );
    SizeRuleStudioBtn( m_btnSubConflict, 196 );
    SizeRuleStudioBtn( m_btnSubAreaWizard, 142 );
    subTabRow->Add( m_btnSubBuilder, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    subTabRow->Add( m_btnSubConflict, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    subTabRow->Add( m_btnSubAreaWizard, 0, wxALIGN_CENTER_VERTICAL );
    subTabRow->AddStretchSpacer( 1 );
    toolV->Add( subTabRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

    wxPanel* toolHairline = new wxPanel( toolCard, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    toolHairline->SetName( wxS( "LixteenHairline" ) );
    toolV->Add( toolHairline, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    // --- Sub-Tab A: No-Code Scope Builder ---
    m_subBuilderPane = new wxPanel( toolCard, wxID_ANY );
    wxBoxSizer* bldV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* br1 = new wxBoxSizer( wxHORIZONTAL );
    br1->Add( new wxStaticText( m_subBuilderPane, wxID_ANY, _( "规则名:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_visRuleName = new wxTextCtrl( m_subBuilderPane, wxID_ANY, wxS( "Custom_Clearance_Rule" ),
                                    wxDefaultPosition, wxSize( FromDIP( 164 ), -1 ) );
    br1->Add( m_visRuleName, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    br1->Add( new wxStaticText( m_subBuilderPane, wxID_ANY, _( "约束类型:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    wxArrayString cChoices;
    for( int k = 0; k < static_cast<int>( lixteen::pcb::StudioConstraintKind::CustomRaw ); ++k )
    {
        cChoices.Add( wxString::FromUTF8(
                lixteen::pcb::ConstraintKindDisplayZh( static_cast<lixteen::pcb::StudioConstraintKind>( k ) ) ) );
    }
    m_visConstraintChoice = new wxChoice( m_subBuilderPane, wxID_ANY, wxDefaultPosition,
                                          wxSize( FromDIP( 214 ), -1 ), cChoices );
    m_visConstraintChoice->SetSelection( 0 );
    br1->Add( m_visConstraintChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    br1->Add( new wxStaticText( m_subBuilderPane, wxID_ANY, _( "生效层:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_visLayerChoice = new wxChoice( m_subBuilderPane, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 118 ), -1 ) );
    br1->Add( m_visLayerChoice, 0, wxALIGN_CENTER_VERTICAL );
    bldV->Add( br1, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    wxArrayString scopeKinds;
    scopeKinds.Add( _( "任意对象 (*)" ) );
    scopeKinds.Add( _( "网络类 (NetClass)" ) );
    scopeKinds.Add( _( "指定网络 (NetName)" ) );
    scopeKinds.Add( _( "器件类 (ComponentClass)" ) );
    scopeKinds.Add( _( "板内规则区域 (Rule Area)" ) );
    scopeKinds.Add( _( "走线 (Track)" ) );
    scopeKinds.Add( _( "SMD 贴片焊盘" ) );
    scopeKinds.Add( _( "通孔焊盘 (TH)" ) );
    scopeKinds.Add( _( "过孔 (Via)" ) );
    scopeKinds.Add( _( "铺铜 (Zone)" ) );
    scopeKinds.Add( _( "板框边缘 (Edge.Cuts)" ) );

    wxBoxSizer* br2 = new wxBoxSizer( wxHORIZONTAL );
    br2->Add( new wxStaticText( m_subBuilderPane, wxID_ANY, _( "对象 A:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_visScopeAKind = new wxChoice( m_subBuilderPane, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 152 ), -1 ), scopeKinds );
    m_visScopeAKind->SetSelection( 1 );
    br2->Add( m_visScopeAKind, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_visScopeAVal = new wxComboBox( m_subBuilderPane, wxID_ANY, wxS( "Default" ),
                                     wxDefaultPosition, wxSize( FromDIP( 126 ), -1 ) );
    br2->Add( m_visScopeAVal, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_visScopeBLbl = new wxStaticText( m_subBuilderPane, wxID_ANY, _( "对象 B:" ) );
    br2->Add( m_visScopeBLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_visScopeBKind = new wxChoice( m_subBuilderPane, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 152 ), -1 ), scopeKinds );
    m_visScopeBKind->SetSelection( 0 );
    br2->Add( m_visScopeBKind, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_visScopeBVal = new wxComboBox( m_subBuilderPane, wxID_ANY, wxEmptyString,
                                     wxDefaultPosition, wxSize( FromDIP( 126 ), -1 ) );
    br2->Add( m_visScopeBVal, 1, wxALIGN_CENTER_VERTICAL );
    bldV->Add( br2, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    wxBoxSizer* br3 = new wxBoxSizer( wxHORIZONTAL );
    m_visValLbl = new wxStaticText( m_subBuilderPane, wxID_ANY, _( "最小间距 (mm):" ) );
    br3->Add( m_visValLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_visValueImperial = isImperial();
    m_visValCtrl = new wxTextCtrl( m_subBuilderPane, wxID_ANY,
            wxString::FromUTF8( lixteen::units::LengthText( 0.25, m_visValueImperial ) ),
                                   wxDefaultPosition, wxSize( FromDIP( 84 ), -1 ) );
    br3->Add( m_visValCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxArrayString disChoices;
    disChoices.Add( wxS( "via track" ) );
    disChoices.Add( wxS( "via" ) );
    disChoices.Add( wxS( "track zone" ) );
    disChoices.Add( wxS( "via track zone" ) );
    disChoices.Add( wxS( "footprint" ) );
    m_visDisallowCombo = new wxComboBox( m_subBuilderPane, wxID_ANY, wxS( "via track" ),
                                         wxDefaultPosition, wxSize( FromDIP( 142 ), -1 ), disChoices );
    m_visDisallowCombo->Hide();
    br3->Add( m_visDisallowCombo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    m_visPreviewLbl = new wxStaticText( m_subBuilderPane, wxID_ANY, _( "自动生成标准底层约束规则，点击右侧按钮添加到最高优先级" ) );
    m_visPreviewLbl->SetName( wxS( "LixteenMacMuted" ) );
    br3->Add( m_visPreviewLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    m_visUpdateRuleBtn = new wxButton( m_subBuilderPane, wxID_ANY, _( "更新选中规则" ) );
    m_visAddRuleBtn    = new wxButton( m_subBuilderPane, wxID_ANY, _( "+ 添加至最高优先级 P1" ) );
    SizeRuleStudioBtn( m_visUpdateRuleBtn, 108 );
    SizeRuleStudioBtn( m_visAddRuleBtn, 166 );
    br3->Add( m_visUpdateRuleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    br3->Add( m_visAddRuleBtn, 0, wxALIGN_CENTER_VERTICAL );
    bldV->Add( br3, 0, wxEXPAND );

    m_subBuilderPane->SetSizer( bldV );
    toolV->Add( m_subBuilderPane, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    // --- Sub-Tab B: "Which Rule Won?" Conflict Simulator ---
    m_subConflictPane = new wxPanel( toolCard, wxID_ANY );
    wxBoxSizer* simV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* sr1 = new wxBoxSizer( wxHORIZONTAL );
    sr1->Add( new wxStaticText( m_subConflictPane, wxID_ANY, _( "试算约束:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_simConstraintChoice = new wxChoice( m_subConflictPane, wxID_ANY, wxDefaultPosition,
                                          wxSize( FromDIP( 196 ), -1 ), cChoices );
    m_simConstraintChoice->SetSelection( 0 );
    sr1->Add( m_simConstraintChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    sr1->Add( new wxStaticText( m_subConflictPane, wxID_ANY, _( "测试层:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_simLayerChoice = new wxChoice( m_subConflictPane, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 100 ), -1 ) );
    sr1->Add( m_simLayerChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    m_simImportSelBtn = new wxButton( m_subConflictPane, wxID_ANY, _( "从画布选中导入" ) );
    m_simRunBtn       = new wxButton( m_subConflictPane, wxID_ANY, _( "立即试算" ) );
    SizeRuleStudioBtn( m_simImportSelBtn, 124 );
    SizeRuleStudioBtn( m_simRunBtn, 86 );
    sr1->Add( m_simImportSelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    sr1->Add( m_simRunBtn, 0, wxALIGN_CENTER_VERTICAL );
    simV->Add( sr1, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    wxArrayString objTypeList;
    objTypeList.Add( wxS( "Track" ) );
    objTypeList.Add( wxS( "SMD" ) );
    objTypeList.Add( wxS( "Through-hole" ) );
    objTypeList.Add( wxS( "Via" ) );
    objTypeList.Add( wxS( "Zone" ) );

    wxBoxSizer* sr2 = new wxBoxSizer( wxHORIZONTAL );
    sr2->Add( new wxStaticText( m_subConflictPane, wxID_ANY, _( "对象 A 网络类:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_simObjANetClass = new wxComboBox( m_subConflictPane, wxID_ANY, wxS( "Default" ),
                                        wxDefaultPosition, wxSize( FromDIP( 108 ), -1 ) );
    sr2->Add( m_simObjANetClass, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    sr2->Add( new wxStaticText( m_subConflictPane, wxID_ANY, _( "所在区域:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_simObjAArea = new wxComboBox( m_subConflictPane, wxID_ANY, wxEmptyString,
                                    wxDefaultPosition, wxSize( FromDIP( 108 ), -1 ) );
    sr2->Add( m_simObjAArea, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_simObjAType = new wxChoice( m_subConflictPane, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 86 ), -1 ), objTypeList );
    m_simObjAType->SetSelection( 0 );
    sr2->Add( m_simObjAType, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    sr2->Add( new wxStaticText( m_subConflictPane, wxID_ANY, _( "对象 B 网络类:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_simObjBNetClass = new wxComboBox( m_subConflictPane, wxID_ANY, wxS( "Default" ),
                                        wxDefaultPosition, wxSize( FromDIP( 108 ), -1 ) );
    sr2->Add( m_simObjBNetClass, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_simObjBType = new wxChoice( m_subConflictPane, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 86 ), -1 ), objTypeList );
    m_simObjBType->SetSelection( 1 );
    sr2->Add( m_simObjBType, 0, wxALIGN_CENTER_VERTICAL );
    simV->Add( sr2, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    m_simResultGrid = new wxGrid( m_subConflictPane, wxID_ANY );
    m_simResultGrid->CreateGrid( 0, 5 );
    m_simResultGrid->SetRowLabelSize( 0 );
    m_simResultGrid->SetColLabelSize( FromDIP( 24 ) );
    m_simResultGrid->SetDefaultRowSize( FromDIP( 23 ), true );
    m_simResultGrid->EnableEditing( false );
    m_simResultGrid->SetMinSize( wxSize( -1, FromDIP( 94 ) ) );
    m_simResultGrid->SetColLabelValue( 0, _( "评估结果" ) );
    m_simResultGrid->SetColLabelValue( 1, _( "规则名称" ) );
    m_simResultGrid->SetColLabelValue( 2, _( "规则值" ) );
    m_simResultGrid->SetColLabelValue( 3, _( "来源" ) );
    m_simResultGrid->SetColLabelValue( 4, _( "命中/排除原因" ) );
    m_simResultGrid->SetColSize( 0, FromDIP( 96 ) );
    m_simResultGrid->SetColSize( 1, FromDIP( 198 ) );
    m_simResultGrid->SetColSize( 2, FromDIP( 124 ) );
    m_simResultGrid->SetColSize( 3, FromDIP( 126 ) );
    m_simResultGrid->SetColSize( 4, FromDIP( 300 ) );
    simV->Add( m_simResultGrid, 1, wxEXPAND | wxBOTTOM, FromDIP( 4 ) );

    m_simSummaryLbl = new wxStaticText( m_subConflictPane, wxID_ANY, _( "选择测试对象并点击「立即试算」，实时查看哪条规则胜出" ) );
    m_simSummaryLbl->SetName( wxS( "LixteenMacMuted" ) );
    simV->Add( m_simSummaryLbl, 0, wxEXPAND );

    m_subConflictPane->SetSizer( simV );
    m_subConflictPane->Hide();
    toolV->Add( m_subConflictPane, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    // --- Sub-Tab C: P1-2 Board-Region (Rule Area) Quick-Wizard ---
    m_subAreaPane = new wxPanel( toolCard, wxID_ANY );
    wxBoxSizer* areaV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* ar1 = new wxBoxSizer( wxHORIZONTAL );
    ar1->Add( new wxStaticText( m_subAreaPane, wxID_ANY, _( "板内规则区域:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_areaNameCombo = new wxComboBox( m_subAreaPane, wxID_ANY, wxS( "BGA_U1" ),
                                      wxDefaultPosition, wxSize( FromDIP( 140 ), -1 ) );
    ar1->Add( m_areaNameCombo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    ar1->Add( new wxStaticText( m_subAreaPane, wxID_ANY, _( "区域场景模板:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    wxArrayString areaPresets;
    areaPresets.Add( _( "BGA 密集扇出降额 (区域间距 + 细线宽)" ) );
    areaPresets.Add( _( "天线 / 射频净空禁布 (禁走线/过孔/铺铜)" ) );
    areaPresets.Add( _( "高压开槽与爬电隔离区 (间距 + 爬电)" ) );
    areaPresets.Add( _( "屏蔽罩 / 机械禁摆区 (禁止放置器件)" ) );
    m_areaPresetChoice = new wxChoice( m_subAreaPane, wxID_ANY, wxDefaultPosition,
                                       wxSize( FromDIP( 266 ), -1 ), areaPresets );
    m_areaPresetChoice->SetSelection( 0 );
    ar1->Add( m_areaPresetChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    ar1->Add( new wxStaticText( m_subAreaPane, wxID_ANY, _( "生效层:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_areaLayerChoice = new wxChoice( m_subAreaPane, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 104 ), -1 ) );
    ar1->Add( m_areaLayerChoice, 0, wxALIGN_CENTER_VERTICAL );
    areaV->Add( ar1, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    wxBoxSizer* ar2 = new wxBoxSizer( wxHORIZONTAL );
    m_areaValLbl = new wxStaticText( m_subAreaPane, wxID_ANY, _( "区域线宽/间距 (mm):" ) );
    ar2->Add( m_areaValLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_areaValCtrl = new wxTextCtrl( m_subAreaPane, wxID_ANY, wxS( "0.09" ),
                                    wxDefaultPosition, wxSize( FromDIP( 80 ), -1 ) );
    ar2->Add( m_areaValCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_areaSummaryLbl = new wxStaticText( m_subAreaPane, wxID_ANY,
                                         _( "将在所选板内 Rule Area 生成高优先级 A.insideArea('BGA_U1') 局部约束规则" ) );
    m_areaSummaryLbl->SetName( wxS( "LixteenMacMuted" ) );
    ar2->Add( m_areaSummaryLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_areaGenerateBtn = new wxButton( m_subAreaPane, wxID_ANY, _( "+ 一键生成区域规则" ) );
    SizeRuleStudioBtn( m_areaGenerateBtn, 152 );
    ar2->Add( m_areaGenerateBtn, 0, wxALIGN_CENTER_VERTICAL );
    areaV->Add( ar2, 0, wxEXPAND );

    m_subAreaPane->SetSizer( areaV );
    m_subAreaPane->Hide();
    toolV->Add( m_subAreaPane, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    toolCard->SetSizer( toolV );
    visV->Add( toolCard, 0, wxEXPAND );
    m_visualStudioPane->SetSizer( visV );

    rootSizer->Insert( 0, m_studioModeBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );
    rootSizer->Insert( 1, m_visualStudioPane, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );

    // Bind events
    m_btnViewVisual->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { SwitchStudioView( true ); } );
    m_btnViewSource->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { SwitchStudioView( false ); } );
    m_btnQuickCompile->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { CompileRulesNow(); } );
    m_btnSubBuilder->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { SwitchBottomToolTabIndex( 0 ); } );
    m_btnSubConflict->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { SwitchBottomToolTabIndex( 1 ); RunConflictSimulation(); } );
    m_btnSubAreaWizard->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { SwitchBottomToolTabIndex( 2 ); } );

    m_areaPresetChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        const int sel = m_areaPresetChoice->GetSelection();
        if( sel == 0 )
        {
            m_areaValLbl->SetLabel( _( "区域线宽/间距 (mm):" ) );
            m_areaValCtrl->SetValue( wxS( "0.09" ) );
            m_areaValCtrl->Enable( true );
            if( m_areaNameCombo->GetValue().IsEmpty() || m_areaNameCombo->GetValue().StartsWith( wxS( "RF_" ) )
                || m_areaNameCombo->GetValue().StartsWith( wxS( "HV_" ) ) || m_areaNameCombo->GetValue().StartsWith( wxS( "SHIELD_" ) ) )
                m_areaNameCombo->SetValue( m_cachedRuleAreas.empty() ? wxString( wxS( "BGA_U1" ) ) : m_cachedRuleAreas.front() );
        }
        else if( sel == 1 )
        {
            m_areaValLbl->SetLabel( _( "禁布对象:" ) );
            m_areaValCtrl->SetValue( wxS( "via track zone" ) );
            m_areaValCtrl->Enable( false );
            if( m_cachedRuleAreas.empty() )
                m_areaNameCombo->SetValue( wxS( "RF_ANT_KEEP" ) );
        }
        else if( sel == 2 )
        {
            m_areaValLbl->SetLabel( _( "高压爬电/间距 (mm):" ) );
            m_areaValCtrl->SetValue( wxS( "2.50" ) );
            m_areaValCtrl->Enable( true );
            if( m_cachedRuleAreas.empty() )
                m_areaNameCombo->SetValue( wxS( "HV_ISOLATION" ) );
        }
        else
        {
            m_areaValLbl->SetLabel( _( "禁摆对象:" ) );
            m_areaValCtrl->SetValue( wxS( "footprint" ) );
            m_areaValCtrl->Enable( false );
            if( m_cachedRuleAreas.empty() )
                m_areaNameCombo->SetValue( wxS( "SHIELD_KEEP" ) );
        }
        if( m_subAreaPane )
            m_subAreaPane->Layout();
    } );
    m_areaGenerateBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        const int      sel   = m_areaPresetChoice ? m_areaPresetChoice->GetSelection() : 0;
        const wxString area  = m_areaNameCombo ? m_areaNameCombo->GetValue().Trim( true ).Trim( false ) : wxString();
        const wxString layer = ( m_areaLayerChoice && m_areaLayerChoice->GetSelection() > 0 )
                                       ? m_areaLayerChoice->GetStringSelection()
                                       : wxString();
        double valMm = -1.0;
        if( m_areaValCtrl && m_areaValCtrl->IsEnabled() )
            m_areaValCtrl->GetValue().ToDouble( &valMm );
        ApplyAreaWizardPreset( sel, area, layer, valMm );
    } );

    m_cbShowManaged->Bind( wxEVT_CHECKBOX, [this]( wxCommandEvent& )
    {
        m_showManagedInGrid = m_cbShowManaged->GetValue();
        refreshVisualRuleGrid();
    } );
    m_btnRuleToggle->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { ToggleSelectedVisualRule(); } );
    m_btnRuleMoveUp->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { MoveSelectedVisualRule( -1 ); } );
    m_btnRuleMoveDown->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { MoveSelectedVisualRule( +1 ); } );
    m_btnRuleDuplicate->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        const int idx = getSelectedUserRuleIndex();
        if( idx < 0 || static_cast<size_t>( idx ) >= m_doc.user_rules_priority_order.size() )
            return;
        lixteen::pcb::StudioRuleEntry copy = m_doc.user_rules_priority_order[static_cast<size_t>( idx )];
        copy.name += "_Copy";
        // BuildRuleSExpr preserves the body and replaces only the name.
        const int position = idx - static_cast<int>( m_doc.user_rules_priority_order.size() );
        for( const auto& slot : m_doc.slots )
        {
            if( slot.index == position )
            {
                m_doc.source.insert( slot.end, "\n" + lixteen::pcb::BuildRuleSExpr( copy ) );
                m_doc = lixteen::pcb::ParseDruRuleDocument( m_doc.source );
                break;
            }
        }
        commitDocumentToEditor( true );
    } );
    m_btnRuleDelete->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        const int idx = getSelectedUserRuleIndex();
        if( idx < 0 || static_cast<size_t>( idx ) >= m_doc.user_rules_priority_order.size() )
            return;
        // Removing a low-priority rule must not slide another rule across a matrix.
        const int position = idx - static_cast<int>( m_doc.user_rules_priority_order.size() );
        for( const auto& slot : m_doc.slots )
        {
            if( slot.index == position )
            {
                m_doc.source.erase( slot.begin, slot.end - slot.begin );
                m_doc = lixteen::pcb::ParseDruRuleDocument( m_doc.source );
                break;
            }
        }
        commitDocumentToEditor( true );
    } );
    m_btnRuleHighlight->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { highlightSelectedVisualRuleOnCanvas(); } );

    m_visualRulesGrid->Bind( wxEVT_GRID_SELECT_CELL, &PANEL_SETUP_RULES::onVisualGridSelectCell, this );
    m_visualRulesGrid->Bind( wxEVT_GRID_CELL_LEFT_DCLICK, &PANEL_SETUP_RULES::onVisualGridDoubleClick, this );

    m_visConstraintChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { updateVisualBuilderFieldsForConstraint(); } );
    m_visScopeAKind->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { refreshScopeValueCombo( m_visScopeAKind, m_visScopeAVal ); } );
    m_visScopeBKind->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { refreshScopeValueCombo( m_visScopeBKind, m_visScopeBVal ); } );
    m_visAddRuleBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { AddVisualRuleFromBuilder(); } );
    m_visUpdateRuleBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        const int idx = getSelectedUserRuleIndex();
        if( idx < 0 || static_cast<size_t>( idx ) >= m_doc.user_rules_priority_order.size() )
            return;
        if( m_doc.user_rules_priority_order[idx].constraint_kind == lixteen::pcb::StudioConstraintKind::CustomRaw )
            return; // Complex expressions are editable only in the source editor.
        const size_t prevSz = m_doc.user_rules_priority_order.size();
        if( AddVisualRuleFromBuilder() && m_doc.user_rules_priority_order.size() == prevSz + 1 )
        {
            m_doc.user_rules_priority_order[static_cast<size_t>( idx ) + 1] = m_doc.user_rules_priority_order[0];
            m_doc.user_rules_priority_order.erase( m_doc.user_rules_priority_order.begin() );
            commitDocumentToEditor( true );
        }
    } );

    m_simImportSelBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { importConflictProbesFromSelection(); RunConflictSimulation(); } );
    m_simRunBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { RunConflictSimulation(); } );
    m_simConstraintChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { RunConflictSimulation(); } );
    m_simLayerChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { RunConflictSimulation(); } );

    populateVisualScopeChoices();
    updateVisualBuilderFieldsForConstraint();
    SwitchStudioView( true );
    SwitchBottomToolTab( false );
}


void PANEL_SETUP_RULES::SwitchStudioView( bool aVisualMode )
{
    m_visualMode = aVisualMode;
    if( aVisualMode )
        syncDocumentFromEditor();

    if( m_visualStudioPane )
        m_visualStudioPane->Show( aVisualMode );
    if( m_builderCard )
        m_builderCard->Show( !aVisualMode );
    if( m_topMargin )
        m_topMargin->ShowItems( !aVisualMode );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    auto styleTab = [&]( wxButton* b, bool active )
    {
        if( !b ) return;
        b->SetName( active ? wxS( "LixteenPrimaryBtn" ) : wxEmptyString );
        b->SetBackgroundColour( active ? pal.accentBlue : pal.btnCapsuleBg );
        b->SetForegroundColour( active ? *wxWHITE : pal.textPrimary );
        LixteenSyncMswControlSubtree( b );
        b->Refresh( false );
    };
    styleTab( m_btnViewVisual, aVisualMode );
    styleTab( m_btnViewSource, !aVisualMode );
    Layout();
}


void PANEL_SETUP_RULES::SwitchBottomToolTab( bool aShowConflictSim )
{
    SwitchBottomToolTabIndex( aShowConflictSim ? 1 : 0 );
}


void PANEL_SETUP_RULES::SwitchBottomToolTabIndex( int aTabIndex )
{
    m_bottomToolTabIdx = std::clamp( aTabIndex, 0, 2 );
    m_showConflictTab  = ( m_bottomToolTabIdx == 1 );
    if( m_subBuilderPane )
        m_subBuilderPane->Show( m_bottomToolTabIdx == 0 );
    if( m_subConflictPane )
        m_subConflictPane->Show( m_bottomToolTabIdx == 1 );
    if( m_subAreaPane )
        m_subAreaPane->Show( m_bottomToolTabIdx == 2 );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    auto styleSub = [&]( wxButton* b, bool active )
    {
        if( !b ) return;
        b->SetName( active ? wxS( "LixteenPrimaryBtn" ) : wxEmptyString );
        b->SetBackgroundColour( active ? pal.accentBlue : pal.btnCapsuleBg );
        b->SetForegroundColour( active ? *wxWHITE : pal.textPrimary );
        LixteenSyncMswControlSubtree( b );
        b->Refresh( false );
    };
    styleSub( m_btnSubBuilder, m_bottomToolTabIdx == 0 );
    styleSub( m_btnSubConflict, m_bottomToolTabIdx == 1 );
    styleSub( m_btnSubAreaWizard, m_bottomToolTabIdx == 2 );
    if( m_visualStudioPane )
        m_visualStudioPane->Layout();
    Layout();
}


bool PANEL_SETUP_RULES::ApplyAreaWizardPreset( int aPresetIdx, const wxString& aAreaName,
                                               const wxString& aLayer, double aValMm )
{
    wxString area = aAreaName;
    area.Trim( true ).Trim( false );
    if( area.IsEmpty() )
        area = wxS( "BGA_U1" );

    const std::string areaStd  = area.ToStdString();
    const std::string layerStd = aLayer.ToStdString();

    auto insertRule = [&]( const std::string& aName, lixteen::pcb::StudioConstraintKind aKind,
                           double aMinMm, const std::string& aDisallow )
    {
        lixteen::pcb::StudioRuleEntry r;
        r.name             = aName;
        r.enabled          = true;
        r.constraint_kind  = aKind;
        r.constraint_token = lixteen::pcb::ConstraintKindToToken( aKind );
        r.condition        = "A.insideArea('" + areaStd + "')";
        r.layer            = layerStd;
        if( aMinMm > 0.0 )
        {
            r.has_min = true;
            r.min_val = aMinMm;
        }
        r.disallow_tokens = aDisallow;

        // Replace existing rule with same name if present, else insert at P1
        auto it = std::find_if( m_doc.user_rules_priority_order.begin(),
                                m_doc.user_rules_priority_order.end(),
                                [&]( const auto& e ) { return e.name == aName; } );
        if( it != m_doc.user_rules_priority_order.end() )
            *it = std::move( r );
        else
            m_doc.user_rules_priority_order.insert( m_doc.user_rules_priority_order.begin(), std::move( r ) );
    };

    if( aPresetIdx == 0 )
    {
        const double v = ( aValMm > 0.02 ) ? aValMm : 0.09;
        insertRule( "Area_" + areaStd + "_TrackWidth", lixteen::pcb::StudioConstraintKind::TrackWidth, v, "" );
        insertRule( "Area_" + areaStd + "_Clearance", lixteen::pcb::StudioConstraintKind::Clearance, v, "" );
        if( m_areaSummaryLbl )
        {
            m_areaSummaryLbl->SetLabel( wxString::Format(
                    _( "✓ 已在 P1 生成区域 [%s] 的 BGA 密集扇出降额规则（线宽与间距 ≥ %.2f mm）" ), area, v ) );
        }
    }
    else if( aPresetIdx == 1 )
    {
        insertRule( "Area_" + areaStd + "_RF_Keepout", lixteen::pcb::StudioConstraintKind::Disallow, 0.0, "via track zone" );
        if( m_areaSummaryLbl )
        {
            m_areaSummaryLbl->SetLabel( wxString::Format(
                    _( "✓ 已在 P1 生成区域 [%s] 的天线/射频净空禁布规则（禁止走线/过孔/铺铜）" ), area ) );
        }
    }
    else if( aPresetIdx == 2 )
    {
        const double creep = ( aValMm > 0.2 ) ? aValMm : 2.50;
        const double clr   = std::max( 0.50, creep * 0.6 );
        insertRule( "Area_" + areaStd + "_HV_Clearance", lixteen::pcb::StudioConstraintKind::Clearance, clr, "" );
        insertRule( "Area_" + areaStd + "_HV_Creepage", lixteen::pcb::StudioConstraintKind::Creepage, creep, "" );
        if( m_areaSummaryLbl )
        {
            m_areaSummaryLbl->SetLabel( wxString::Format(
                    _( "✓ 已在 P1 生成区域 [%s] 的高压隔离规则（电气间隙 %.2f mm · 爬电 %.2f mm）" ), area, clr, creep ) );
        }
    }
    else
    {
        insertRule( "Area_" + areaStd + "_No_Footprint", lixteen::pcb::StudioConstraintKind::Disallow, 0.0, "footprint" );
        if( m_areaSummaryLbl )
        {
            m_areaSummaryLbl->SetLabel( wxString::Format(
                    _( "✓ 已在 P1 生成区域 [%s] 的屏蔽罩/机械禁摆规则（禁止放置器件）" ), area ) );
        }
    }

    commitDocumentToEditor( true );
    return true;
}


void PANEL_SETUP_RULES::SyncManagedBlocksFromDisk()
{
    if( !m_frame || m_frame->Prj().IsNullProject() || !m_textEditor )
        return;

    // Selecting a deferred page can fire before its first data transfer.
    // Never build a new document from just the managed sections in that case.
    if( m_originalText.empty() && m_textEditor->GetText().empty() )
        return;

    const std::string diskText = ReadDruFileUtf8( wxString( lixteen::pcb::DrcDraftPath( m_frame->GetDesignRulesPath().ToStdWstring() ).wstring() ) );
    if( diskText.empty() )
        return;

    auto normalizeLines = []( std::string text )
    {
        std::erase( text, '\r' );
        while( !text.empty() && text.back() == '\n' )
            text.pop_back();
        return text;
    };
    if( normalizeLines( diskText ) == normalizeLines( m_originalText.ToStdString( wxConvUTF8 ) ) )
        return;
    if( normalizeLines( diskText ) == normalizeLines( m_textEditor->GetText().ToStdString( wxConvUTF8 ) ) )
        return;
    const auto  diskDoc = lixteen::pcb::ParseDruRuleDocument( diskText );
    std::string curText = std::string( m_textEditor->GetText().ToUTF8() );
    if( curText.empty() )
        curText = "(version 1)\n";

    curText = lixteen::pcb::UpsertManagedDruBlock(
            curText, lixteen::pcb::kAdMatrixBeginMarker, lixteen::pcb::kAdMatrixEndMarker, diskDoc.ad_matrix_block );
    curText = lixteen::pcb::UpsertManagedDruBlock(
            curText, lixteen::pcb::kClassMatrixBeginMarker, lixteen::pcb::kClassMatrixEndMarker, diskDoc.class_matrix_block );
    curText = lixteen::pcb::UpsertManagedDruBlock(
            curText, lixteen::pcb::kXSignalBeginMarker, lixteen::pcb::kXSignalEndMarker, diskDoc.xsignal_block );

    const wxString mergedWx = wxString::FromUTF8( curText );
    if( mergedWx != m_textEditor->GetText() )
    {
        m_textEditor->SetText( mergedWx );
        m_textEditor->Colourise( 0, -1 );
    }
    syncDocumentFromEditor();
}


void PANEL_SETUP_RULES::syncDocumentFromEditor()
{
    if( !m_textEditor )
        return;
    m_doc = lixteen::pcb::ParseDruRuleDocument( std::string( m_textEditor->GetText().ToUTF8() ) );
    refreshVisualRuleGrid();
    if( m_showConflictTab )
        RunConflictSimulation();
}


void PANEL_SETUP_RULES::commitDocumentToEditor( bool aCompile )
{
    if( !m_textEditor )
        return;
    const std::string serialized = lixteen::pcb::SerializeDruRuleDocument( m_doc );
    m_textEditor->SetText( wxString::FromUTF8( serialized ) );
    m_doc = lixteen::pcb::ParseDruRuleDocument( serialized );
    m_textEditor->Colourise( 0, -1 );
    if( auto* dlg = PAGED_DIALOG::GetDialog( this ) )
        dlg->SetModified();
    if( aCompile )
        CompileRulesNow();
    refreshVisualRuleGrid();
    if( m_showConflictTab )
        RunConflictSimulation();
}


void PANEL_SETUP_RULES::refreshVisualRuleGrid()
{
    if( !m_visualRulesGrid )
        return;

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    const bool imp = isImperial();

    size_t enabledUser = 0;
    for( const auto& r : m_doc.user_rules_priority_order )
        if( r.enabled ) ++enabledUser;

    if( m_priorityDiagram )
        m_priorityDiagram->SetStats( enabledUser, m_doc.user_rules_priority_order.size(),
                                     m_doc.managed_rules_priority_order.size() );

    // Rebuilding rows also produces selection events. Only an actual selection
    // should load a rule into the editor and replace its uncommitted draft.
    wxEventBlocker selectionBlocker( m_visualRulesGrid, wxEVT_GRID_SELECT_CELL );
    const int selectedRow = m_visualRulesGrid->GetGridCursorRow();
    m_visualRulesGrid->BeginBatch();
    if( m_visualRulesGrid->GetNumberRows() > 0 )
        m_visualRulesGrid->DeleteRows( 0, m_visualRulesGrid->GetNumberRows() );

    auto appendRow = [&]( const wxString& aPrio, bool aEnabled, const lixteen::pcb::StudioRuleEntry& r,
                          const wxString& aOrigin, bool aIsManaged )
    {
        const int row = m_visualRulesGrid->GetNumberRows();
        m_visualRulesGrid->AppendRows( 1 );
        m_visualRulesGrid->SetCellValue( row, 0, aPrio );
        m_visualRulesGrid->SetCellValue( row, 1, aEnabled ? _( "✓ 启用" ) : _( "⏸ 暂停" ) );
        m_visualRulesGrid->SetCellValue( row, 2, wxString::FromUTF8( r.name ) );
        m_visualRulesGrid->SetCellValue( row, 3, wxString::FromUTF8( lixteen::pcb::FormatConstraintSummary( r, imp ) ) );
        m_visualRulesGrid->SetCellValue( row, 4, wxString::FromUTF8( lixteen::pcb::FormatScopeSummaryZh( r.condition ) ) );
        const wxString lyr = r.layer.empty() ? _( "全部层" ) : wxString::FromUTF8( r.layer );
        m_visualRulesGrid->SetCellValue( row, 5, lyr + wxS( " · " ) + aOrigin );

        m_visualRulesGrid->SetCellAlignment( row, 0, wxALIGN_CENTRE, wxALIGN_CENTRE );
        m_visualRulesGrid->SetCellAlignment( row, 1, wxALIGN_CENTRE, wxALIGN_CENTRE );

        const wxColour okCol  = pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 );
        const wxColour disCol = pal.textSecondary;
        const wxColour mngBg  = pal.dark ? wxColour( 30, 36, 46 ) : wxColour( 244, 247, 251 );

        for( int c = 0; c < 6; ++c )
        {
            m_visualRulesGrid->SetCellBackgroundColour( row, c, aIsManaged ? mngBg : pal.cardBg );
            m_visualRulesGrid->SetCellTextColour( row, c, aEnabled ? pal.textPrimary : disCol );
        }
        m_visualRulesGrid->SetCellTextColour( row, 1, aEnabled ? okCol : disCol );
        if( !aIsManaged && row == 0 && aEnabled )
            m_visualRulesGrid->SetCellTextColour( row, 0, okCol );
    };

    for( size_t i = 0; i < m_doc.user_rules_priority_order.size(); ++i )
    {
        const wxString pLbl = ( i == 0 ) ? _( "P1 ★" ) : wxString::Format( wxS( "P%zu" ), i + 1 );
        appendRow( pLbl, m_doc.user_rules_priority_order[i].enabled,
                   m_doc.user_rules_priority_order[i], _( "自定义" ), false );
    }

    if( m_showManagedInGrid )
    {
        for( const auto& mr : m_doc.managed_rules_priority_order )
        {
            wxString org = _( "托管" );
            if( mr.managed_origin == "class_matrix" ) org = _( "类间矩阵" );
            else if( mr.managed_origin == "ad_matrix" ) org = _( "对象矩阵" );
            else if( mr.managed_origin == "xsignal" ) org = _( "xSignal" );
            appendRow( _( "矩阵" ), mr.enabled, mr, org, true );
        }
    }

    if( selectedRow >= 0 && selectedRow < m_visualRulesGrid->GetNumberRows() )
        m_visualRulesGrid->SetGridCursor( selectedRow, 0 );
    m_visualRulesGrid->EndBatch();
    m_visualRulesGrid->ForceRefresh();
}


void PANEL_SETUP_RULES::populateVisualScopeChoices()
{
    m_cachedNetClasses.clear();
    m_cachedCompClasses.clear();
    m_cachedRuleAreas.clear();
    m_cachedCopperLayers.clear();

    m_cachedNetClasses.push_back( wxS( "Default" ) );
    if( m_frame && !m_frame->Prj().IsNullProject() )
    {
        if( auto ns = m_frame->Prj().GetProjectFile().NetSettings() )
        {
            for( const auto& [name, nc] : ns->GetNetclasses() )
            {
                if( nc && !name.IsEmpty() && name != NETCLASS::Default )
                    m_cachedNetClasses.push_back( name );
            }
        }
        if( auto cs = m_frame->Prj().GetProjectFile().ComponentClassSettings() )
        {
            for( const auto& a : cs->GetComponentClassAssignments() )
            {
                if( !a.GetComponentClass().IsEmpty() )
                    m_cachedCompClasses.push_back( a.GetComponentClass() );
            }
        }
    }

    if( BOARD* board = m_frame ? m_frame->GetBoard() : nullptr )
    {
        for( const ZONE* z : board->Zones() )
        {
            if( z && z->GetIsRuleArea() && !z->GetZoneName().IsEmpty() )
            {
                const wxString zn = z->GetZoneName();
                if( std::find( m_cachedRuleAreas.begin(), m_cachedRuleAreas.end(), zn ) == m_cachedRuleAreas.end() )
                    m_cachedRuleAreas.push_back( zn );
            }
        }
        LSET cuLayers = board->GetEnabledLayers() & LSET::AllCuMask();
        for( PCB_LAYER_ID lid : cuLayers.Seq() )
            m_cachedCopperLayers.push_back( board->GetLayerName( lid ) );
    }

    if( m_visLayerChoice )
    {
        const wxString prev = m_visLayerChoice->GetStringSelection();
        m_visLayerChoice->Clear();
        m_visLayerChoice->Append( _( "全部铜层" ) );
        m_visLayerChoice->Append( wxS( "outer" ) );
        m_visLayerChoice->Append( wxS( "inner" ) );
        for( const wxString& l : m_cachedCopperLayers )
            m_visLayerChoice->Append( l );
        const int f = prev.IsEmpty() ? 0 : m_visLayerChoice->FindString( prev );
        m_visLayerChoice->SetSelection( f != wxNOT_FOUND ? f : 0 );
    }

    if( m_simLayerChoice )
    {
        m_simLayerChoice->Clear();
        for( const wxString& l : m_cachedCopperLayers )
            m_simLayerChoice->Append( l );
        if( m_simLayerChoice->GetCount() == 0 )
            m_simLayerChoice->Append( wxS( "F.Cu" ) );
        m_simLayerChoice->SetSelection( 0 );
    }

    auto fillCombo = []( wxComboBox* cb, const std::vector<wxString>& vals, const wxString& fallback )
    {
        if( !cb ) return;
        const wxString prev = cb->GetValue();
        cb->Clear();
        for( const wxString& v : vals )
            cb->Append( v );
        cb->SetValue( !prev.IsEmpty() ? prev : fallback );
    };

    if( m_areaLayerChoice )
    {
        m_areaLayerChoice->Clear();
        m_areaLayerChoice->Append( _( "全部铜层" ) );
        m_areaLayerChoice->Append( wxS( "outer" ) );
        m_areaLayerChoice->Append( wxS( "inner" ) );
        for( const wxString& l : m_cachedCopperLayers )
            m_areaLayerChoice->Append( l );
        m_areaLayerChoice->SetSelection( 0 );
    }

    fillCombo( m_simObjANetClass, m_cachedNetClasses, wxS( "Default" ) );
    fillCombo( m_simObjBNetClass, m_cachedNetClasses, wxS( "Default" ) );
    fillCombo( m_simObjAArea, m_cachedRuleAreas, wxEmptyString );
    fillCombo( m_areaNameCombo, m_cachedRuleAreas, wxS( "BGA_U1" ) );

    refreshScopeValueCombo( m_visScopeAKind, m_visScopeAVal );
    refreshScopeValueCombo( m_visScopeBKind, m_visScopeBVal );
}


void PANEL_SETUP_RULES::refreshScopeValueCombo( wxChoice* aKindChoice, wxComboBox* aValCombo )
{
    if( !aKindChoice || !aValCombo )
        return;

    const auto kind = static_cast<lixteen::pcb::StudioScopeKind>( std::max( 0, aKindChoice->GetSelection() ) );
    aValCombo->Clear();
    const bool needsText = ( kind == lixteen::pcb::StudioScopeKind::NetClass
                             || kind == lixteen::pcb::StudioScopeKind::NetName
                             || kind == lixteen::pcb::StudioScopeKind::ComponentClass
                             || kind == lixteen::pcb::StudioScopeKind::RuleArea );
    aValCombo->Enable( needsText );

    if( kind == lixteen::pcb::StudioScopeKind::NetClass )
    {
        for( const wxString& s : m_cachedNetClasses ) aValCombo->Append( s );
        aValCombo->SetValue( m_cachedNetClasses.empty() ? wxString( wxS( "Default" ) ) : m_cachedNetClasses.front() );
    }
    else if( kind == lixteen::pcb::StudioScopeKind::ComponentClass )
    {
        for( const wxString& s : m_cachedCompClasses ) aValCombo->Append( s );
        aValCombo->SetValue( m_cachedCompClasses.empty() ? wxString( wxS( "BGA_Class" ) ) : m_cachedCompClasses.front() );
    }
    else if( kind == lixteen::pcb::StudioScopeKind::RuleArea )
    {
        for( const wxString& s : m_cachedRuleAreas ) aValCombo->Append( s );
        aValCombo->SetValue( m_cachedRuleAreas.empty() ? wxString( wxS( "BGA_Area" ) ) : m_cachedRuleAreas.front() );
    }
    else if( kind == lixteen::pcb::StudioScopeKind::NetName )
    {
        if( BOARD* board = m_frame ? m_frame->GetBoard() : nullptr )
        {
            int added = 0;
            for( const NETINFO_ITEM* ni : board->GetNetInfo() )
            {
                if( ni && ni->GetNetCode() > 0 && !ni->GetNetname().IsEmpty() )
                {
                    aValCombo->Append( ni->GetNetname() );
                    if( ++added >= 80 ) break;
                }
            }
        }
        if( aValCombo->GetCount() > 0 )
            aValCombo->SetSelection( 0 );
    }
    else
    {
        aValCombo->SetValue( wxEmptyString );
    }
}


void PANEL_SETUP_RULES::updateVisualBuilderFieldsForConstraint()
{
    if( !m_visConstraintChoice || !m_visValLbl || !m_visValCtrl || !m_visDisallowCombo )
        return;

    const auto kind = static_cast<lixteen::pcb::StudioConstraintKind>(
            std::max( 0, m_visConstraintChoice->GetSelection() ) );
    const bool singleObj = lixteen::pcb::IsSingleObjectConstraintKind( kind );

    if( m_visScopeBLbl ) m_visScopeBLbl->Show( !singleObj );
    if( m_visScopeBKind ) m_visScopeBKind->Show( !singleObj );
    if( m_visScopeBVal ) m_visScopeBVal->Show( !singleObj );

    const bool isDis = ( kind == lixteen::pcb::StudioConstraintKind::Disallow );
    m_visValCtrl->Show( !isDis );
    m_visDisallowCombo->Show( isDis );

    const wxString u = isImperial() ? wxS( "mil" ) : wxS( "mm" );
    if( isDis )
        m_visValLbl->SetLabel( _( "禁止对象:" ) );
    else if( kind == lixteen::pcb::StudioConstraintKind::ViaCount )
        m_visValLbl->SetLabel( _( "最大过孔数 (个):" ) );
    else if( kind == lixteen::pcb::StudioConstraintKind::TrackAngle )
        m_visValLbl->SetLabel( _( "最小折角 (度):" ) );
    else if( kind == lixteen::pcb::StudioConstraintKind::Skew || kind == lixteen::pcb::StudioConstraintKind::DiffPairUncoupled )
        m_visValLbl->SetLabel( wxString::Format( _( "最大允许值 (%s):" ), u ) );
    else
        m_visValLbl->SetLabel( wxString::Format( _( "最小允许值 (%s):" ), u ) );

    if( m_subBuilderPane )
        m_subBuilderPane->Layout();
}


int PANEL_SETUP_RULES::getSelectedUserRuleIndex() const
{
    if( !m_visualRulesGrid )
        return -1;
    const int row = m_visualRulesGrid->GetGridCursorRow();
    if( row < 0 || static_cast<size_t>( row ) >= m_doc.user_rules_priority_order.size() )
        return -1;
    return row;
}


bool PANEL_SETUP_RULES::AddVisualRuleFromBuilder()
{
    if( !m_visRuleName || !m_visConstraintChoice )
        return false;

    lixteen::pcb::StudioRuleEntry rule;
    rule.name = m_visRuleName->GetValue().Trim( true ).Trim( false ).ToStdString();
    if( rule.name.empty() )
        rule.name = "Lixteen_Rule_" + std::to_string( m_doc.user_rules_priority_order.size() + 1 );

    rule.constraint_kind  = static_cast<lixteen::pcb::StudioConstraintKind>(
            std::max( 0, m_visConstraintChoice->GetSelection() ) );
    rule.constraint_token = lixteen::pcb::ConstraintKindToToken( rule.constraint_kind );
    rule.enabled          = true;

    if( m_visLayerChoice && m_visLayerChoice->GetSelection() > 0 )
        rule.layer = m_visLayerChoice->GetStringSelection().ToStdString();

    lixteen::pcb::StudioScopeSpec sa{
        static_cast<lixteen::pcb::StudioScopeKind>( std::max( 0, m_visScopeAKind->GetSelection() ) ),
        m_visScopeAVal->GetValue().Trim( true ).Trim( false ).ToStdString()
    };
    lixteen::pcb::StudioScopeSpec sb{
        static_cast<lixteen::pcb::StudioScopeKind>( std::max( 0, m_visScopeBKind->GetSelection() ) ),
        m_visScopeBVal->GetValue().Trim( true ).Trim( false ).ToStdString()
    };
    rule.condition = lixteen::pcb::BuildScopeExpression( sa, sb, rule.IsSingleObjectConstraint() );

    if( rule.constraint_kind == lixteen::pcb::StudioConstraintKind::Disallow )
    {
        rule.disallow_tokens = m_visDisallowCombo->GetValue().Trim( true ).Trim( false ).ToStdString();
    }
    else
    {
        double rawVal = 0.0;
        if( !m_visValCtrl->GetValue().Trim( true ).Trim( false ).ToCDouble( &rawVal ) || rawVal < 0.0 )
            return false;

        const double valMm = rule.IsUnitless() ? rawVal : ( isImperial() ? rawVal * 0.0254 : rawVal );
        if( rule.constraint_kind == lixteen::pcb::StudioConstraintKind::ViaCount
            || rule.constraint_kind == lixteen::pcb::StudioConstraintKind::Skew
            || rule.constraint_kind == lixteen::pcb::StudioConstraintKind::DiffPairUncoupled )
        {
            rule.has_max = true;
            rule.max_val = valMm;
        }
        else
        {
            rule.has_min = true;
            rule.min_val = valMm;
        }
    }

    // Insert at index 0 = P1 (highest priority)
    m_doc.user_rules_priority_order.insert( m_doc.user_rules_priority_order.begin(), std::move( rule ) );
    commitDocumentToEditor( true );
    if( m_visualRulesGrid && m_visualRulesGrid->GetNumberRows() > 0 )
        m_visualRulesGrid->SetGridCursor( 0, 0 );
    return true;
}


bool PANEL_SETUP_RULES::ToggleSelectedVisualRule()
{
    const int idx = getSelectedUserRuleIndex();
    if( idx < 0 || static_cast<size_t>( idx ) >= m_doc.user_rules_priority_order.size() )
        return false;
    m_doc.user_rules_priority_order[static_cast<size_t>( idx )].enabled =
            !m_doc.user_rules_priority_order[static_cast<size_t>( idx )].enabled;
    commitDocumentToEditor( true );
    return true;
}


bool PANEL_SETUP_RULES::MoveSelectedVisualRule( int aDelta )
{
    const int idx = getSelectedUserRuleIndex();
    if( idx < 0 )
        return false;
    if( !lixteen::pcb::MoveUserRulePriority( m_doc, static_cast<size_t>( idx ), aDelta ) )
        return false;
    commitDocumentToEditor( true );
    const int newRow = idx + aDelta;
    if( m_visualRulesGrid && newRow >= 0 && newRow < m_visualRulesGrid->GetNumberRows() )
    {
        m_visualRulesGrid->SelectRow( newRow );
        m_visualRulesGrid->SetGridCursor( newRow, 0 );
    }
    return true;
}


void PANEL_SETUP_RULES::loadSelectedRuleIntoBuilder()
{
    const int idx = getSelectedUserRuleIndex();
    if( idx < 0 || static_cast<size_t>( idx ) >= m_doc.user_rules_priority_order.size() )
        return;
    const auto& r = m_doc.user_rules_priority_order[static_cast<size_t>( idx )];
    if( m_visRuleName )
        m_visRuleName->SetValue( wxString::FromUTF8( r.name ) );
    if( m_visConstraintChoice && r.constraint_kind != lixteen::pcb::StudioConstraintKind::CustomRaw )
    {
        m_visConstraintChoice->SetSelection( static_cast<int>( r.constraint_kind ) );
        updateVisualBuilderFieldsForConstraint();
    }
    if( m_visValCtrl && !r.IsUnitless() )
    {
        const double v = r.has_min ? r.min_val : ( r.has_max ? r.max_val : r.opt_val );
        m_visValCtrl->ChangeValue( wxString::FromUTF8(
                lixteen::units::LengthText( v, isImperial() ) ) );
    }
    else if( m_visValCtrl && r.constraint_kind != lixteen::pcb::StudioConstraintKind::Disallow )
    {
        const double v = r.has_min ? r.min_val : r.max_val;
        m_visValCtrl->SetValue( wxString::Format( wxS( "%d" ), static_cast<int>( std::llround( v ) ) ) );
    }
}


void PANEL_SETUP_RULES::importConflictProbesFromSelection()
{
    if( !m_frame )
        return;

    auto extractObj = [&]( const EDA_ITEM* item, wxComboBox* ncCb, wxComboBox* areaCb, wxChoice* typeCh )
    {
        if( !item ) return;
        if( const auto* conn = dynamic_cast<const BOARD_CONNECTED_ITEM*>( item ) )
        {
            if( NETINFO_ITEM* ni = conn->GetNet(); ni && ni->GetNetClass() && ncCb )
                ncCb->SetValue( ni->GetNetClass()->GetName() );
        }
        if( typeCh )
        {
            if( item->Type() == PCB_TRACE_T || item->Type() == PCB_ARC_T ) typeCh->SetSelection( 0 );
            else if( item->Type() == PCB_PAD_T )
            {
                const auto* pad = static_cast<const PAD*>( item );
                typeCh->SetSelection( pad->GetAttribute() == PAD_ATTRIB::SMD ? 1 : 2 );
            }
            else if( item->Type() == PCB_VIA_T ) typeCh->SetSelection( 3 );
            else if( item->Type() == PCB_ZONE_T ) typeCh->SetSelection( 4 );
        }
        if( areaCb && m_frame->GetBoard() )
        {
            areaCb->SetValue( wxEmptyString );
            const VECTOR2I pos = item->GetPosition();
            for( const ZONE* z : m_frame->GetBoard()->Zones() )
            {
                if( z && z->GetIsRuleArea() && !z->GetZoneName().IsEmpty() && z->HitTest( pos ) )
                {
                    areaCb->SetValue( z->GetZoneName() );
                    break;
                }
            }
        }
    };

    std::vector<const EDA_ITEM*> selItems;
    for( const EDA_ITEM* it : m_frame->GetCurrentSelection() )
    {
        if( it )
            selItems.push_back( it );
        if( selItems.size() >= 2 )
            break;
    }

    if( selItems.size() >= 1 )
        extractObj( selItems[0], m_simObjANetClass, m_simObjAArea, m_simObjAType );
    if( selItems.size() >= 2 )
        extractObj( selItems[1], m_simObjBNetClass, nullptr, m_simObjBType );
}


void PANEL_SETUP_RULES::SetConflictProbeClasses( const wxString& aClassA, const wxString& aClassB )
{
    if( m_simObjANetClass )
        m_simObjANetClass->SetValue( aClassA );
    if( m_simObjBNetClass )
        m_simObjBNetClass->SetValue( aClassB );
}


void PANEL_SETUP_RULES::RunConflictSimulation()
{
    if( !m_simResultGrid || !m_simConstraintChoice )
        return;

    const auto cKind = static_cast<lixteen::pcb::StudioConstraintKind>(
            std::max( 0, m_simConstraintChoice->GetSelection() ) );
    const std::string layer = m_simLayerChoice ? m_simLayerChoice->GetStringSelection().ToStdString() : std::string( "F.Cu" );

    lixteen::pcb::ConflictProbeObject objA;
    objA.net_class = m_simObjANetClass ? m_simObjANetClass->GetValue().ToStdString() : "Default";
    objA.rule_area = m_simObjAArea ? m_simObjAArea->GetValue().ToStdString() : "";
    objA.obj_type  = m_simObjAType ? m_simObjAType->GetStringSelection().ToStdString() : "Track";

    lixteen::pcb::ConflictProbeObject objB;
    objB.net_class = m_simObjBNetClass ? m_simObjBNetClass->GetValue().ToStdString() : "Default";
    objB.obj_type  = m_simObjBType ? m_simObjBType->GetStringSelection().ToStdString() : "SMD";

    std::string fallback = "板设置默认约束";
    if( BOARD* b = m_frame ? m_frame->GetBoard() : nullptr )
    {
        const double minClrMm = pcbIUScale.IUTomm( b->GetDesignSettings().m_MinClearance );
        const double minWidMm = pcbIUScale.IUTomm( b->GetDesignSettings().m_TrackMinWidth );
        if( cKind == lixteen::pcb::StudioConstraintKind::Clearance )
            fallback = wxString::Format( _( "板级默认最小间距 %.3f mm" ), minClrMm ).ToStdString();
        else if( cKind == lixteen::pcb::StudioConstraintKind::TrackWidth )
            fallback = wxString::Format( _( "板级默认最小线宽 %.3f mm" ), minWidMm ).ToStdString();
    }

    const auto res = lixteen::pcb::EvaluateRuleConflicts(
            m_doc, cKind, layer, objA, objB, isImperial(), fallback );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    const wxColour winBg = pal.dark ? wxColour( 26, 56, 40 ) : wxColour( 232, 250, 238 );
    const wxColour winFg = pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 );

    m_simResultGrid->BeginBatch();
    if( m_simResultGrid->GetNumberRows() > 0 )
        m_simResultGrid->DeleteRows( 0, m_simResultGrid->GetNumberRows() );

    for( const auto& c : res.candidates )
    {
        const int r = m_simResultGrid->GetNumberRows();
        m_simResultGrid->AppendRows( 1 );
        const wxString st = res.indeterminate && ( c.matched || c.reason == "无法判定，请用实际对象校验" )
                            ? _( "无法判定" ) : c.is_winner ? _( "★ 最终生效" )
                            : ( c.is_overridden ? _( "被高优先覆盖" ) : _( "未命中" ) );
        m_simResultGrid->SetCellValue( r, 0, st );
        m_simResultGrid->SetCellValue( r, 1, wxString::FromUTF8( c.rule_name ) );
        m_simResultGrid->SetCellValue( r, 2, wxString::FromUTF8( c.value_summary ) );
        m_simResultGrid->SetCellValue( r, 3, wxString::FromUTF8( c.origin ) );
        m_simResultGrid->SetCellValue( r, 4, wxString::FromUTF8( c.reason ) );

        for( int col = 0; col < 5; ++col )
        {
            m_simResultGrid->SetCellBackgroundColour( r, col, c.is_winner ? winBg : pal.cardBg );
            m_simResultGrid->SetCellTextColour( r, col, c.is_winner ? winFg : pal.textSecondary );
        }
    }

    {
        const int  r      = m_simResultGrid->GetNumberRows();
        const bool fbWins = !res.indeterminate && res.winner_index < 0;
        m_simResultGrid->AppendRows( 1 );
        m_simResultGrid->SetCellValue( r, 0, res.indeterminate ? _( "无法判定" ) :
                                              fbWins ? _( "★ 默认兜底生效" ) : _( "已被上方规则覆盖" ) );
        m_simResultGrid->SetCellValue( r, 1, _( "(板设置 / 网络类默认)" ) );
        m_simResultGrid->SetCellValue( r, 2, wxString::FromUTF8( res.fallback_summary ) );
        m_simResultGrid->SetCellValue( r, 3, _( "板级默认" ) );
        m_simResultGrid->SetCellValue( r, 4, res.indeterminate ? _( "请用实际对象校验" ) :
                                              fbWins ? _( "无自定义规则命中，回退默认" ) : _( "由高优先级规则接管" ) );
        for( int col = 0; col < 5; ++col )
        {
            m_simResultGrid->SetCellBackgroundColour( r, col, fbWins ? winBg : pal.cardBg );
            m_simResultGrid->SetCellTextColour( r, col, fbWins ? winFg : pal.textSecondary );
        }
    }

    m_simResultGrid->EndBatch();
    m_simResultGrid->ForceRefresh();

    if( res.indeterminate )
    {
        m_lastConflictWinner.clear();
        if( m_simSummaryLbl )
            m_simSummaryLbl->SetLabel( _( "无法判定，请用实际对象校验" ) );
    }
    else if( res.winner_index >= 0 && static_cast<size_t>( res.winner_index ) < res.candidates.size() )
    {
        const auto& w = res.candidates[static_cast<size_t>( res.winner_index )];
        m_lastConflictWinner = wxString::FromUTF8( w.rule_name );
        if( m_simSummaryLbl )
        {
            m_simSummaryLbl->SetLabel( wxString::Format(
                    _( "✓ 胜出规则：[%s]（%s · %s）" ),
                    m_lastConflictWinner, wxString::FromUTF8( w.value_summary ),
                    wxString::FromUTF8( w.origin ) ) );
        }
    }
    else
    {
        m_lastConflictWinner = _( "(默认兜底)" );
        if( m_simSummaryLbl )
            m_simSummaryLbl->SetLabel( _( "✓ 当前组合未命中自定义规则，将使用板设置 / 网络类默认约束" ) );
    }
}


wxString PANEL_SETUP_RULES::GetConflictWinnerRuleName() const
{
    return m_lastConflictWinner;
}


void PANEL_SETUP_RULES::highlightSelectedVisualRuleOnCanvas()
{
    if( !m_frame || !m_visualRulesGrid )
        return;
    const int row = m_visualRulesGrid->GetGridCursorRow();
    if( row < 0 )
        return;

    const wxString ruleName = m_visualRulesGrid->GetCellValue( row, 2 );
    if( ruleName.IsEmpty() )
        return;

    std::vector<std::shared_ptr<DRC_RULE>> rules;
    try
    {
        wxString txt = m_textEditor->GetText();
        txt = m_frame->GetBoard()->ConvertCrossReferencesToKIIDs( txt );
        DRC_RULES_PARSER parser( txt, _( "DRC rules" ) );
        parser.Parse( rules, nullptr );
    }
    catch( ... )
    {
        return;
    }

    std::shared_ptr<DRC_RULE> target;
    for( const auto& r : rules )
    {
        if( r && r->m_Name == ruleName )
        {
            target = r;
            break;
        }
    }
    if( !target )
        return;

    if( target->m_Condition && !target->m_Condition->GetExpression().IsEmpty() )
        target->m_Condition->Compile( nullptr );

    std::shared_ptr<DRC_ENGINE> engine = m_frame->GetBoard()->GetDesignSettings().m_DRCEngine;
    if( !engine )
        return;

    std::vector<BOARD_ITEM*> matches;
    for( BOARD_ITEM* item : engine->GetItemsMatchingRule( target, nullptr ) )
    {
        if( item && item->Type() != PCB_NETINFO_T && item->Type() != PCB_GENERATOR_T && item->Type() != PCB_GROUP_T )
            matches.push_back( item );
    }
    m_frame->FocusOnItems( matches );
    if( m_visPreviewLbl )
    {
        m_visPreviewLbl->SetLabel( wxString::Format(
                _( "已在画布定位规则 [%s] 的 %zu 个命中对象" ), ruleName, matches.size() ) );
    }
}


void PANEL_SETUP_RULES::onUnitsChanged( wxCommandEvent& aEvent )
{
    const bool mil = isImperial();
    if( m_visValCtrl && m_visConstraintChoice && mil != m_visValueImperial )
    {
        lixteen::pcb::StudioRuleEntry entry;
        entry.constraint_kind = static_cast<lixteen::pcb::StudioConstraintKind>(
                std::max( 0, m_visConstraintChoice->GetSelection() ) );
        double value = 0.0;
        if( !entry.IsUnitless() && entry.constraint_kind != lixteen::pcb::StudioConstraintKind::Disallow
            && m_visValCtrl->GetValue().ToCDouble( &value ) )
        {
            const double mm = m_visValueImperial ? value * 0.0254 : value;
            m_visValCtrl->ChangeValue( wxString::FromUTF8( lixteen::units::LengthText( mm, mil ) ) );
        }
        m_visValueImperial = mil;
    }
    updateVisualBuilderFieldsForConstraint();
    refreshVisualRuleGrid();
    if( m_showConflictTab )
        RunConflictSimulation();
    aEvent.Skip();
}


void PANEL_SETUP_RULES::onVisualGridSelectCell( wxGridEvent& aEvent )
{
    aEvent.Skip();
    CallAfter( [this]() { loadSelectedRuleIntoBuilder(); } );
}


void PANEL_SETUP_RULES::onVisualGridDoubleClick( wxGridEvent& aEvent )
{
    const int row = aEvent.GetRow();
    const int col = aEvent.GetCol();
    if( col == 1 && row >= 0 && static_cast<size_t>( row ) < m_doc.user_rules_priority_order.size() )
    {
        m_visualRulesGrid->SetGridCursor( row, col );
        ToggleSelectedVisualRule();
    }
    else
    {
        aEvent.Skip();
    }
}
