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

#include <pcb_edit_frame.h>
#include <pcbnew_settings.h>
#include <dialog_update_pcb.h>
#include <board.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <footprint.h>
#include <netclass.h>
#include <pad.h>
#include <pcb_field.h>
#include <project.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <ratsnest/ratsnest_data.h>
#include "widgets/wx_html_report_panel.h"
#include <netlist_reader/pcb_netlist.h>
#include <netlist_reader/board_netlist_updater.h>
#include <pcb_group.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_selection_tool.h>
#include <view/view_controls.h>
#include <kiface_base.h>
#include <kiplatform/ui.h>
#include <lixteen_pcb_impedance_sync.h>
#include <lixteen_theme_bridge.h>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>

namespace
{

constexpr const char* kDiffAndImpedanceEcoId = "lixteen:diff_and_impedance";

struct EcoDialogSessionAux
{
    std::unordered_set<std::string> autoNoOpFieldIds;
    std::unordered_set<std::string> seenLowPriorityMetadataIds;
};

static std::unordered_map<const DIALOG_UPDATE_PCB*, EcoDialogSessionAux> s_ecoDialogAux;

static bool IsBulkFieldMetadataEcoId( const std::string& aId )
{
    return aId.rfind( "upd_fields:", 0 ) == 0;
}

static wxString NormalizeEcoFieldText( const wxString& aRaw )
{
    wxString s = aRaw;
    s.Trim( true ).Trim( false );
    if( s == wxS( "~" ) )
        return wxEmptyString;
    return s;
}

// Detect idempotent empty/whitespace/tilde-equivalent custom property & description field updates
// so repeated F8 presses do NOT re-report a false dirty "更新自定义属性与描述字段" diff loop!
static bool IsNoOpFieldMetadataEcoItem( BOARD* aBoard, NETLIST* aNetlist, bool aLookupByTimestamp,
                                        bool aRemoveExtraFields, const LIXTEEN_ECO_CHANGE_ITEM& aItem )
{
    if( !aBoard || !aNetlist || !IsBulkFieldMetadataEcoId( aItem.id ) || aItem.ref.IsEmpty() )
        return false;

    COMPONENT* comp = aNetlist->GetComponentByReference( aItem.ref );
    if( !comp )
        return false;

    FOOTPRINT* fp = nullptr;
    if( aLookupByTimestamp && !comp->GetKIIDs().empty() )
    {
        KIID_PATH path = comp->GetPath();
        path.push_back( comp->GetKIIDs().front() );
        fp = aBoard->FindFootprintByPath( path );
    }
    if( !fp )
        fp = aBoard->FindFootprintByReference( aItem.ref );
    if( !fp )
        return false;

    std::map<wxString, wxString> fpFields;
    for( PCB_FIELD* field : fp->GetFields() )
    {
        if( !field || field->IsReference() || field->IsValue() || field->IsComponentClass() )
            continue;
        fpFields[field->GetName()] = NormalizeEcoFieldText( field->GetText() );
    }

    auto compFields = comp->GetFields();
    compFields.erase( GetCanonicalFieldName( FIELD_T::REFERENCE ) );
    compFields.erase( GetCanonicalFieldName( FIELD_T::VALUE ) );
    compFields.erase( GetCanonicalFieldName( FIELD_T::FOOTPRINT ) );
    compFields.erase( wxT( "Component Class" ) );

    for( const auto& [name, val] : compFields )
    {
        const wxString normComp = NormalizeEcoFieldText( val );
        const auto     itFp     = fpFields.find( name );
        const wxString normFp   = ( itFp != fpFields.end() ) ? itFp->second : wxString();
        if( normComp != normFp )
            return false;
    }

    if( aRemoveExtraFields )
    {
        for( PCB_FIELD* field : fp->GetFields() )
        {
            if( !field || field->IsMandatory() || field->IsReference() || field->IsValue() || field->IsComponentClass() )
                continue;
            if( compFields.count( field->GetName() ) == 0 && !NormalizeEcoFieldText( field->GetText() ).IsEmpty() )
                return false;
        }
    }

    return true;
}

struct DiffAndImpedanceVerifyReport
{
    DIALOG_UPDATE_PCB::EcoValidateState state = DIALOG_UPDATE_PCB::EcoValidateState::Passed;
    wxString                            detail;
    int                                 diffPairCount      = 0;
    int                                 constrainedPairs   = 0;
    int                                 unconstrainedPairs = 0;
};

static DiffAndImpedanceVerifyReport EvaluateDiffAndImpedanceEcoState(
        BOARD* aBoard, PROJECT& aPrj, const NETLIST* aNetlist )
{
    DiffAndImpedanceVerifyReport rep;
    if( !aBoard || aPrj.IsNullProject() )
    {
        rep.state  = DIALOG_UPDATE_PCB::EcoValidateState::Failed;
        rep.detail = wxString::FromUTF8( "审查不通过：当前未关联有效工程文件（.kicad_pro），无法写入网络类与差分阻抗规则" );
        return rep;
    }

    const int copperLayers = aBoard->GetCopperLayerCount();
    if( copperLayers < 2 )
    {
        rep.state  = DIALOG_UPDATE_PCB::EcoValidateState::Failed;
        rep.detail = wxString::FromUTF8( "审查不通过：当前板卡有效铜层数不足 2 层，无法计算层叠特征阻抗" );
        return rep;
    }

    std::set<wxString> allNets;
    for( NETINFO_ITEM* ni : aBoard->GetNetInfo() )
    {
        if( ni && ni->GetNetCode() > 0 && !ni->GetNetname().IsEmpty() )
            allNets.insert( ni->GetNetname() );
    }
    if( aNetlist )
    {
        for( unsigned ci = 0; ci < aNetlist->GetCount(); ++ci )
        {
            const COMPONENT* comp = const_cast<NETLIST*>( aNetlist )->GetComponent( ci );
            if( !comp )
                continue;
            for( unsigned ni = 0; ni < comp->GetNetCount(); ++ni )
            {
                const COMPONENT_NET& cn = comp->GetNet( ni );
                if( !cn.GetNetName().IsEmpty() )
                    allNets.insert( cn.GetNetName() );
            }
        }
    }

    std::shared_ptr<NET_SETTINGS> ns = aPrj.GetProjectFile().NetSettings();
    if( !ns )
        ns = aBoard->GetDesignSettings().m_NetSettings;

    const BOARD_DESIGN_SETTINGS& bds = aBoard->GetDesignSettings();
    bool hasBoardPresetDp = false;
    for( size_t i = 1; i < bds.m_DiffPairDimensionsList.size(); ++i )
    {
        if( bds.m_DiffPairDimensionsList[i].m_Width > 0 && bds.m_DiffPairDimensionsList[i].m_Gap > 0 )
        {
            hasBoardPresetDp = true;
            break;
        }
    }

    std::set<wxString> visitedPosNets;
    wxString           firstMissingPair;

    auto checkPositiveDiffNet = [&]( const wxString& posNet, const wxString& negNet )
    {
        if( posNet.IsEmpty() || negNet.IsEmpty() || !visitedPosNets.insert( posNet ).second )
            return;
        ++rep.diffPairCount;

        bool hasValidDpRule = false;
        if( ns )
        {
            std::shared_ptr<NETCLASS> nc = ns->GetEffectiveNetClass( posNet );
            if( nc && nc->GetDiffPairWidth() > 0 && nc->GetDiffPairGap() > 0 )
                hasValidDpRule = true;
        }
        if( !hasValidDpRule && hasBoardPresetDp )
            hasValidDpRule = true;

        if( hasValidDpRule )
        {
            ++rep.constrainedPairs;
        }
        else
        {
            ++rep.unconstrainedPairs;
            if( firstMissingPair.IsEmpty() )
                firstMissingPair = posNet + wxS( " / " ) + negNet;
        }
    };

    for( const wxString& netName : allNets )
    {
        wxString complementNet;
        wxString baseDpName;
        const int pol = DRC_ENGINE::MatchDpSuffix( netName, complementNet, baseDpName );
        if( pol == 1 && allNets.count( complementNet ) > 0 )
            checkPositiveDiffNet( netName, complementNet );
    }

    if( rep.diffPairCount == 0 )
    {
        rep.state = DIALOG_UPDATE_PCB::EcoValidateState::Passed;
        rep.detail = wxString::Format(
                wxString::FromUTF8( "预检通过：当前设计未检出差分对网络，将按 %d 层板叠构同步已启用的单端阻抗规则" ),
                copperLayers );
    }
    else if( rep.unconstrainedPairs > 0 )
    {
        rep.state = DIALOG_UPDATE_PCB::EcoValidateState::Warning;
        rep.detail = wxString::Format(
                wxString::FromUTF8( "检出 %d 对差分网络，其中 %d 对（如 %s）尚未显式配置 Netclass 差分线宽/线距，请核对阻抗约束" ),
                rep.diffPairCount, rep.unconstrainedPairs, firstMissingPair );
    }
    else
    {
        rep.state = DIALOG_UPDATE_PCB::EcoValidateState::Passed;
        rep.detail = wxString::Format(
                wxString::FromUTF8( "预检通过：已核验 %d 对差分网络的 Netclass 线宽/线距约束及 %d 层板叠构参数" ),
                rep.diffPairCount, copperLayers );
    }

    return rep;
}

static void SizeEcoToolbarButton( wxButton* aBtn, int aMinDipW, int aHeightDip = 28 )
{
    if( !aBtn )
        return;
    const int    tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
    const wxSize sz( std::max( aBtn->FromDIP( aMinDipW ), tw + aBtn->FromDIP( 26 ) ),
                     aBtn->FromDIP( aHeightDip ) );
    aBtn->SetMinSize( sz );
    aBtn->SetSize( sz );
}

struct EcoColumns
{
    int xCheck = 0;
    int wCheck = 0;
    int xCat   = 0;
    int wCat   = 0;
    int xRef   = 0;
    int wRef   = 0;
    int xDesc  = 0;
    int wDesc  = 0;
    int xVal   = 0;
    int wVal   = 0;
    int xSync  = 0;
    int wSync  = 0;
};

EcoColumns computeEcoColumns( int aTotalWidth, const wxWindow* aWin )
{
    EcoColumns c;
    const int  padL = aWin->FromDIP( 10 );
    const int  padR = aWin->FromDIP( 10 );
    c.wCheck        = aWin->FromDIP( 30 );
    c.wCat          = aWin->FromDIP( 104 );
    c.wRef          = aWin->FromDIP( 96 );
    c.wVal          = aWin->FromDIP( 118 );
    c.wSync         = aWin->FromDIP( 94 );

    const int fixedW = padL + padR + c.wCheck + c.wCat + c.wRef + c.wVal + c.wSync;
    c.wDesc          = std::max( aWin->FromDIP( 180 ), aTotalWidth - fixedW );

    c.xCheck = padL;
    c.xCat   = c.xCheck + c.wCheck;
    c.xRef   = c.xCat + c.wCat;
    c.xDesc  = c.xRef + c.wRef;
    c.xVal   = c.xDesc + c.wDesc;
    c.xSync  = c.xVal + c.wVal;
    return c;
}

std::unique_ptr<wxGraphicsContext> createGcForDc( wxDC& aDc )
{
    if( auto* memDc = dynamic_cast<wxMemoryDC*>( &aDc ) )
        return std::unique_ptr<wxGraphicsContext>( wxGraphicsContext::Create( *memDc ) );
    if( auto* winDc = dynamic_cast<wxWindowDC*>( &aDc ) )
        return std::unique_ptr<wxGraphicsContext>( wxGraphicsContext::Create( *winDc ) );
    return nullptr;
}

wxString ecoCategoryTitle( LIXTEEN_ECO_CATEGORY aCat )
{
    switch( aCat )
    {
    case LIXTEEN_ECO_CATEGORY::ADD_FOOTPRINT:       return wxString::FromUTF8( "新增封装" );
    case LIXTEEN_ECO_CATEGORY::REPLACE_FOOTPRINT:   return wxString::FromUTF8( "替换封装" );
    case LIXTEEN_ECO_CATEGORY::UPDATE_PARAMETERS:   return wxString::FromUTF8( "更新器件参数" );
    case LIXTEEN_ECO_CATEGORY::CHANGE_PAD_NET:      return wxString::FromUTF8( "修改焊盘网络" );
    case LIXTEEN_ECO_CATEGORY::UPDATE_ZONE_NET:     return wxString::FromUTF8( "更新覆铜/过孔网络" );
    case LIXTEEN_ECO_CATEGORY::DELETE_FOOTPRINT:    return wxString::FromUTF8( "删除多余封装" );
    case LIXTEEN_ECO_CATEGORY::RULES_AND_DIFFPAIRS: return wxString::FromUTF8( "差分对与阻抗规则" );
    }
    return wxString::FromUTF8( "其他变更" );
}

wxString ecoCategoryShortTag( LIXTEEN_ECO_CATEGORY aCat )
{
    switch( aCat )
    {
    case LIXTEEN_ECO_CATEGORY::ADD_FOOTPRINT:       return wxString::FromUTF8( "新增封装" );
    case LIXTEEN_ECO_CATEGORY::REPLACE_FOOTPRINT:   return wxString::FromUTF8( "替换封装" );
    case LIXTEEN_ECO_CATEGORY::UPDATE_PARAMETERS:   return wxString::FromUTF8( "参数更新" );
    case LIXTEEN_ECO_CATEGORY::CHANGE_PAD_NET:      return wxString::FromUTF8( "网络变更" );
    case LIXTEEN_ECO_CATEGORY::UPDATE_ZONE_NET:     return wxString::FromUTF8( "覆铜网络" );
    case LIXTEEN_ECO_CATEGORY::DELETE_FOOTPRINT:    return wxString::FromUTF8( "删除封装" );
    case LIXTEEN_ECO_CATEGORY::RULES_AND_DIFFPAIRS: return wxString::FromUTF8( "差分/阻抗" );
    }
    return wxString::FromUTF8( "变更" );
}

void ecoCategoryColors( LIXTEEN_ECO_CATEGORY    aCat,
                        const LIXTEEN_UI_PALETTE& aPal,
                        wxColour&               aOutBg,
                        wxColour&               aOutFg )
{
    switch( aCat )
    {
    case LIXTEEN_ECO_CATEGORY::ADD_FOOTPRINT:
        aOutBg = aPal.accentBlueSoftBg;
        aOutFg = aPal.accentBlueSoftFg;
        return;
    case LIXTEEN_ECO_CATEGORY::REPLACE_FOOTPRINT:
        aOutBg = aPal.accentVioletSoftBg;
        aOutFg = aPal.accentVioletSoftFg;
        return;
    case LIXTEEN_ECO_CATEGORY::UPDATE_PARAMETERS:
        aOutBg = aPal.accentTealSoftBg;
        aOutFg = aPal.accentTealSoftFg;
        return;
    case LIXTEEN_ECO_CATEGORY::CHANGE_PAD_NET:
        aOutBg = aPal.accentCopperSoftBg;
        aOutFg = aPal.accentCopperSoftFg;
        return;
    case LIXTEEN_ECO_CATEGORY::UPDATE_ZONE_NET:
        aOutBg = aPal.accentAmberSoftBg;
        aOutFg = aPal.accentAmberSoftFg;
        return;
    case LIXTEEN_ECO_CATEGORY::DELETE_FOOTPRINT:
        aOutBg = aPal.accentRedSoftBg;
        aOutFg = aPal.accentRedSoftFg;
        return;
    case LIXTEEN_ECO_CATEGORY::RULES_AND_DIFFPAIRS:
        aOutBg = aPal.accentGreenSoftBg;
        aOutFg = aPal.accentGreenSoftFg;
        return;
    }
    aOutBg = aPal.pillSlotBg;
    aOutFg = aPal.textSecondary;
}

void drawFilledDot( wxDC&           aDc,
                    wxGraphicsContext* aGc,
                    double          aCenterX,
                    double          aCenterY,
                    double          aRadius,
                    const wxColour& aFill,
                    bool            aHollow = false )
{
    if( aGc )
    {
        if( aHollow )
        {
            aGc->SetBrush( *wxTRANSPARENT_BRUSH );
            aGc->SetPen( wxPen( aFill, 1 ) );
        }
        else
        {
            aGc->SetBrush( wxBrush( aFill ) );
            aGc->SetPen( *wxTRANSPARENT_PEN );
        }
        aGc->DrawEllipse( aCenterX - aRadius, aCenterY - aRadius, aRadius * 2.0, aRadius * 2.0 );
    }
    else
    {
        aDc.SetBrush( aHollow ? *wxTRANSPARENT_BRUSH : wxBrush( aFill ) );
        aDc.SetPen( aHollow ? wxPen( aFill, 1 ) : *wxTRANSPARENT_PEN );
        aDc.DrawCircle( wxRound( aCenterX ), wxRound( aCenterY ), wxRound( aRadius ) );
    }
}

void drawRoundedBox( wxDC&              aDc,
                     wxGraphicsContext* aGc,
                     const wxRect&      aRect,
                     double             aRadius,
                     const wxColour&    aFill,
                     const wxColour&    aBorder )
{
    if( aGc )
    {
        aGc->SetBrush( aFill.IsOk() ? wxBrush( aFill ) : *wxTRANSPARENT_BRUSH );
        aGc->SetPen( aBorder.IsOk() ? wxPen( aBorder, 1 ) : *wxTRANSPARENT_PEN );
        aGc->DrawRoundedRectangle( aRect.x + 0.5, aRect.y + 0.5,
                                   std::max( 1, aRect.width - 1 ),
                                   std::max( 1, aRect.height - 1 ),
                                   aRadius );
    }
    else
    {
        aDc.SetBrush( aFill.IsOk() ? wxBrush( aFill ) : *wxTRANSPARENT_BRUSH );
        aDc.SetPen( aBorder.IsOk() ? wxPen( aBorder, 1 ) : *wxTRANSPARENT_PEN );
        aDc.DrawRoundedRectangle( aRect, aRadius );
    }
}

// state: 0 = unchecked, 1 = checked, 2 = indeterminate
void drawTriCheckbox( wxDC&                     aDc,
                      wxGraphicsContext*        aGc,
                      const wxRect&             aRect,
                      int                       aState,
                      const LIXTEEN_UI_PALETTE& aPal )
{
    const double r = std::max( 3.0, aRect.height * 0.22 );
    if( aState > 0 )
    {
        drawRoundedBox( aDc, aGc, aRect, r, aPal.accentBlue, aPal.accentBlue );
        if( aGc )
        {
            wxGraphicsPenInfo penInfo( *wxWHITE );
            penInfo.Width( std::max( 1.6, aRect.height * 0.12 ) );
            penInfo.Cap( wxCAP_ROUND );
            penInfo.Join( wxJOIN_ROUND );
            aGc->SetPen( aGc->CreatePen( penInfo ) );
            if( aState == 1 )
            {
                wxGraphicsPath p = aGc->CreatePath();
                p.MoveToPoint( aRect.x + aRect.width * 0.24, aRect.y + aRect.height * 0.52 );
                p.AddLineToPoint( aRect.x + aRect.width * 0.43, aRect.y + aRect.height * 0.72 );
                p.AddLineToPoint( aRect.x + aRect.width * 0.77, aRect.y + aRect.height * 0.30 );
                aGc->StrokePath( p );
            }
            else
            {
                aGc->StrokeLine( aRect.x + aRect.width * 0.26, aRect.y + aRect.height * 0.50,
                                 aRect.x + aRect.width * 0.74, aRect.y + aRect.height * 0.50 );
            }
        }
        else
        {
            aDc.SetPen( wxPen( *wxWHITE, 2 ) );
            if( aState == 1 )
            {
                aDc.DrawLine( aRect.x + 3, aRect.y + aRect.height / 2,
                              aRect.x + aRect.width * 4 / 9, aRect.y + aRect.height - 4 );
                aDc.DrawLine( aRect.x + aRect.width * 4 / 9, aRect.y + aRect.height - 4,
                              aRect.x + aRect.width - 3, aRect.y + 4 );
            }
            else
            {
                aDc.DrawLine( aRect.x + 3, aRect.y + aRect.height / 2,
                              aRect.x + aRect.width - 3, aRect.y + aRect.height / 2 );
            }
        }
    }
    else
    {
        drawRoundedBox( aDc, aGc, aRect, r, aPal.inputBg, aPal.hairline );
    }
}

} // namespace


// ============================================================================
// Header Summary Pills (owner-drawn rounded badges with 🟢/🔴 status dots)
// ============================================================================
class DIALOG_UPDATE_PCB::EcoSummaryPanel : public wxPanel
{
public:
    explicit EcoSummaryPanel( wxWindow* aParent ) :
        wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( FromDIP( wxSize( 340, 32 ) ) );
        Bind( wxEVT_PAINT, &EcoSummaryPanel::onPaint, this );
    }

    void SetStats( const EcoSummaryStats& aStats )
    {
        m_stats = aStats;
        Refresh( false );
    }

private:
    struct PillSpec
    {
        wxString text;
        wxColour bg;
        wxColour fg;
        bool     hasDot = false;
        wxColour dotColor;
    };

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize sz = GetClientSize();

        dc.SetBrush( wxBrush( pal.chromeBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.GetWidth(), sz.GetHeight() );

        std::vector<PillSpec> pills;
        pills.push_back( {
                wxString::Format( wxString::FromUTF8( "已选 %d / %d" ), m_stats.checked, m_stats.total ),
                pal.accentBlueSoftBg,
                pal.accentBlueSoftFg,
                false,
                wxColour() } );

        if( m_stats.hasValidated )
        {
            pills.push_back( {
                    wxString::Format( wxString::FromUTF8( "通过 %d" ), m_stats.passed + m_stats.warning ),
                    pal.accentGreenSoftBg,
                    pal.accentGreenSoftFg,
                    true,
                    pal.accentGreen } );

            if( m_stats.failed > 0 )
            {
                pills.push_back( {
                        wxString::Format( wxString::FromUTF8( "不通过 %d" ), m_stats.failed ),
                        pal.accentRedSoftBg,
                        pal.accentRedSoftFg,
                        true,
                        pal.accentRed } );
            }
        }
        else if( m_stats.checked > 0 )
        {
            pills.push_back( {
                    wxString::FromUTF8( "待审查" ),
                    pal.pillSlotBg,
                    pal.textSecondary,
                    true,
                    pal.textSecondary } );
        }

        if( m_stats.hasSynced )
        {
            pills.push_back( {
                    wxString::Format( wxString::FromUTF8( "已同步 %d" ), m_stats.synced ),
                    pal.accentTealSoftBg,
                    pal.accentTealSoftFg,
                    true,
                    pal.accentGreen } );
        }

        dc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_SEMIBOLD, -1.0 ) );
        std::unique_ptr<wxGraphicsContext> gc = createGcForDc( dc );

        const int pillH = FromDIP( 24 );
        const int padX  = FromDIP( 10 );
        const int gap   = FromDIP( 6 );
        const int dotR  = FromDIP( 4 );
        const int y     = ( sz.GetHeight() - pillH ) / 2;

        // Right-align pills inside the summary panel
        int totalW = 0;
        std::vector<int> widths;
        widths.reserve( pills.size() );
        for( const PillSpec& p : pills )
        {
            wxCoord tw = 0, th = 0;
            dc.GetTextExtent( p.text, &tw, &th );
            int w = padX * 2 + tw + ( p.hasDot ? ( dotR * 2 + FromDIP( 6 ) ) : 0 );
            widths.push_back( w );
            totalW += w;
        }
        if( pills.size() > 1 )
            totalW += gap * static_cast<int>( pills.size() - 1 );

        int curX = std::max( 0, sz.GetWidth() - totalW );
        for( size_t i = 0; i < pills.size(); ++i )
        {
            const PillSpec& p = pills[ i ];
            const int       w = widths[ i ];
            wxRect          r( curX, y, w, pillH );
            drawRoundedBox( dc, gc.get(), r, pillH / 2.0, p.bg, wxColour() );

            int textX = curX + padX;
            if( p.hasDot )
            {
                drawFilledDot( dc, gc.get(), textX + dotR, y + pillH / 2.0, dotR, p.dotColor );
                textX += dotR * 2 + FromDIP( 6 );
            }
            wxCoord tw = 0, th = 0;
            dc.GetTextExtent( p.text, &tw, &th );
            dc.SetTextForeground( p.fg );
            dc.DrawText( p.text, textX, y + ( pillH - th ) / 2 );

            curX += w + gap;
        }
    }

    EcoSummaryStats m_stats;
};


// ============================================================================
// Column Header Bar aligned with EcoListCtrl
// ============================================================================
class DIALOG_UPDATE_PCB::EcoHeaderBar : public wxPanel
{
public:
    EcoHeaderBar( wxWindow* aParent, wxWindow* aListRef ) :
        wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE ),
        m_listRef( aListRef )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( FromDIP( wxSize( 100, 30 ) ) );
        Bind( wxEVT_PAINT, &EcoHeaderBar::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize sz = GetClientSize();

        dc.SetBrush( wxBrush( pal.subBarBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.GetWidth(), sz.GetHeight() );

        const int refW = ( m_listRef && m_listRef->GetClientSize().GetWidth() > 120 )
                                 ? m_listRef->GetClientSize().GetWidth()
                                 : sz.GetWidth();
        const EcoColumns cols = computeEcoColumns( refW, this );

        dc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_SEMIBOLD, -1.0 ) );
        dc.SetTextForeground( pal.textSecondary );

        auto drawCol = [&]( int aX, const wxString& aLabel )
        {
            wxCoord tw = 0, th = 0;
            dc.GetTextExtent( aLabel, &tw, &th );
            dc.DrawText( aLabel, aX, ( sz.GetHeight() - th ) / 2 );
        };

        drawCol( cols.xCat,  wxString::FromUTF8( "变更类别" ) );
        drawCol( cols.xRef,  wxString::FromUTF8( "位号 / 对象" ) );
        drawCol( cols.xDesc, wxString::FromUTF8( "同步变更说明" ) );
        drawCol( cols.xVal,  wxString::FromUTF8( "审查状态" ) );
        drawCol( cols.xSync, wxString::FromUTF8( "同步结果" ) );

        dc.SetPen( wxPen( pal.hairline, 1 ) );
        dc.DrawLine( 0, sz.GetHeight() - 1, sz.GetWidth(), sz.GetHeight() - 1 );
    }

    wxWindow* m_listRef = nullptr;
};


// ============================================================================
// Interactive Grouped ECO Review List (wxVListBox with 🟢/🔴 Status Dots)
// ============================================================================
class DIALOG_UPDATE_PCB::EcoListCtrl : public wxVListBox
{
public:
    enum class RowKind
    {
        GroupHeader = 0,
        Item,
        EmptyState
    };

    struct DisplayRow
    {
        RowKind              kind        = RowKind::Item;
        LIXTEEN_ECO_CATEGORY category    = LIXTEEN_ECO_CATEGORY::ADD_FOOTPRINT;
        size_t               entryIndex  = 0;
        int                  groupTotal  = 0;
        int                  groupChecked = 0;
        int                  groupPassed = 0;
        int                  groupFailed = 0;
        wxString             emptyTitle;
        wxString             emptySub;
    };

    explicit EcoListCtrl( wxWindow* aParent, DIALOG_UPDATE_PCB* aOwner ) :
        wxVListBox( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE ),
        m_owner( aOwner )
    {
        SetMargins( 0, 0 );
        Bind( wxEVT_LEFT_DOWN, &EcoListCtrl::onLeftDown, this );
        Bind( wxEVT_LEFT_DCLICK, &EcoListCtrl::onLeftDClick, this );
        Bind( wxEVT_KEY_DOWN, &EcoListCtrl::onKeyDown, this );
        Bind( wxEVT_LISTBOX, &EcoListCtrl::onSelectionChanged, this );
        Bind( wxEVT_SIZE, &EcoListCtrl::onSize, this );
    }

    void SetRows( std::vector<DisplayRow> aRows )
    {
        m_rows = std::move( aRows );
        SetItemCount( m_rows.size() );
        RefreshAll();
    }

    const std::vector<DisplayRow>& GetRows() const { return m_rows; }

    void SelectEntryIndex( int aEntryIdx )
    {
        for( size_t i = 0; i < m_rows.size(); ++i )
        {
            if( m_rows[ i ].kind == RowKind::Item && static_cast<int>( m_rows[ i ].entryIndex ) == aEntryIdx )
            {
                SetSelection( static_cast<int>( i ) );
                ScrollToRow( i );
                RefreshRow( i );
                return;
            }
        }
    }

protected:
    wxCoord OnMeasureItem( size_t aRow ) const override
    {
        if( aRow >= m_rows.size() )
            return FromDIP( LixteenScaleUiDip( 38 ) );

        const DisplayRow& row = m_rows[ aRow ];
        if( row.kind == RowKind::EmptyState )
            return FromDIP( 180 );
        if( row.kind == RowKind::GroupHeader )
            return FromDIP( LixteenScaleUiDip( 34 ) );

        if( m_owner && row.entryIndex < m_owner->m_entries.size() )
        {
            const EcoEntry& e = m_owner->m_entries[ row.entryIndex ];
            if( ( e.validateState == EcoValidateState::Failed ||
                  e.validateState == EcoValidateState::Warning ||
                  e.executeState == EcoExecuteState::Failed ) &&
                !e.runtimeDetail.IsEmpty() )
            {
                return FromDIP( LixteenScaleUiDip( 60 ) );
            }
        }
        return FromDIP( LixteenScaleUiDip( 40 ) );
    }

    void OnDrawBackground( wxDC& aDc, const wxRect& aRect, size_t aRow ) const override
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        wxColour bg = pal.surfaceBg;

        if( aRow < m_rows.size() )
        {
            const DisplayRow& row = m_rows[ aRow ];
            if( row.kind == RowKind::GroupHeader )
            {
                bg = pal.subBarBg;
            }
            else if( row.kind == RowKind::Item )
            {
                if( IsSelected( aRow ) )
                    bg = pal.accentBlueSoftBg;
                else
                    bg = ( aRow % 2 == 1 ) ? pal.cardBg : pal.surfaceBg;
            }
        }

        aDc.SetBrush( wxBrush( bg ) );
        aDc.SetPen( *wxTRANSPARENT_PEN );
        aDc.DrawRectangle( aRect );
    }

    void OnDrawItem( wxDC& aDc, const wxRect& aRect, size_t aRow ) const override
    {
        if( aRow >= m_rows.size() || !m_owner )
            return;

        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const DisplayRow&         row = m_rows[ aRow ];
        std::unique_ptr<wxGraphicsContext> gc = createGcForDc( aDc );

        if( row.kind == RowKind::EmptyState )
        {
            drawEmptyState( aDc, gc.get(), aRect, row, pal );
            return;
        }

        const EcoColumns cols = computeEcoColumns( aRect.GetWidth(), this );

        if( row.kind == RowKind::GroupHeader )
        {
            drawGroupHeader( aDc, gc.get(), aRect, cols, row, pal );
            return;
        }

        if( row.entryIndex >= m_owner->m_entries.size() )
            return;

        drawItemRow( aDc, gc.get(), aRect, cols, m_owner->m_entries[ row.entryIndex ], IsSelected( aRow ), pal );
    }

private:
    void drawEmptyState( wxDC&                     aDc,
                         wxGraphicsContext*        aGc,
                         const wxRect&             aRect,
                         const DisplayRow&         aRow,
                         const LIXTEEN_UI_PALETTE& aPal ) const
    {
        const int cx = aRect.x + aRect.width / 2;
        const int cy = aRect.y + aRect.height / 2 - FromDIP( 12 );
        drawFilledDot( aDc, aGc, cx, cy - FromDIP( 22 ), FromDIP( 11 ), aPal.accentGreenSoftBg );
        drawFilledDot( aDc, aGc, cx, cy - FromDIP( 22 ), FromDIP( 5 ), aPal.accentGreen );

        aDc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_SEMIBOLD, 0.5 ) );
        aDc.SetTextForeground( aPal.textPrimary );
        wxCoord tw = 0, th = 0;
        aDc.GetTextExtent( aRow.emptyTitle, &tw, &th );
        aDc.DrawText( aRow.emptyTitle, cx - tw / 2, cy );

        aDc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.8 ) );
        aDc.SetTextForeground( aPal.textSecondary );
        aDc.GetTextExtent( aRow.emptySub, &tw, &th );
        aDc.DrawText( aRow.emptySub, cx - tw / 2, cy + FromDIP( 24 ) );
    }

    void drawGroupHeader( wxDC&                     aDc,
                          wxGraphicsContext*        aGc,
                          const wxRect&             aRect,
                          const EcoColumns&         aCols,
                          const DisplayRow&         aRow,
                          const LIXTEEN_UI_PALETTE& aPal ) const
    {
        const int cbSize = FromDIP( 15 );
        const wxRect cbRect( aRect.x + aCols.xCheck + FromDIP( 4 ),
                             aRect.y + ( aRect.height - cbSize ) / 2,
                             cbSize, cbSize );
        int triState = 0;
        if( aRow.groupChecked == aRow.groupTotal && aRow.groupTotal > 0 )
            triState = 1;
        else if( aRow.groupChecked > 0 )
            triState = 2;

        drawTriCheckbox( aDc, aGc, cbRect, triState, aPal );

        const wxString title = ecoCategoryTitle( aRow.category );
        aDc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_SEMIBOLD, -0.4 ) );
        aDc.SetTextForeground( aPal.textPrimary );
        wxCoord tw = 0, th = 0;
        aDc.GetTextExtent( title, &tw, &th );
        aDc.DrawText( title, aRect.x + aCols.xCat, aRect.y + ( aRect.height - th ) / 2 );

        const wxString countTxt =
                wxString::Format( wxString::FromUTF8( "已选 %d / %d 项" ), aRow.groupChecked, aRow.groupTotal );
        aDc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -1.0 ) );
        aDc.SetTextForeground( aPal.textSecondary );
        wxCoord cw = 0, ch = 0;
        aDc.GetTextExtent( countTxt, &cw, &ch );
        aDc.DrawText( countTxt, aRect.x + aCols.xCat + tw + FromDIP( 10 ), aRect.y + ( aRect.height - ch ) / 2 );

        // Right-side mini validation summary dots for this category
        if( m_owner->m_hasValidated && ( aRow.groupPassed > 0 || aRow.groupFailed > 0 ) )
        {
            int curX = aRect.x + aCols.xVal;
            const int midY = aRect.y + aRect.height / 2;
            const int dotR = FromDIP( 4 );
            if( aRow.groupPassed > 0 )
            {
                drawFilledDot( aDc, aGc, curX + dotR, midY, dotR, aPal.accentGreen );
                wxString pt = wxString::Format( wxS( "%d" ), aRow.groupPassed );
                aDc.SetTextForeground( aPal.accentGreenSoftFg );
                wxCoord pw = 0, ph = 0;
                aDc.GetTextExtent( pt, &pw, &ph );
                aDc.DrawText( pt, curX + dotR * 2 + FromDIP( 4 ), midY - ph / 2 );
                curX += dotR * 2 + pw + FromDIP( 14 );
            }
            if( aRow.groupFailed > 0 )
            {
                drawFilledDot( aDc, aGc, curX + dotR, midY, dotR, aPal.accentRed );
                wxString ft = wxString::Format( wxS( "%d" ), aRow.groupFailed );
                aDc.SetTextForeground( aPal.accentRedSoftFg );
                wxCoord fw = 0, fh = 0;
                aDc.GetTextExtent( ft, &fw, &fh );
                aDc.DrawText( ft, curX + dotR * 2 + FromDIP( 4 ), midY - fh / 2 );
            }
        }

        aDc.SetPen( wxPen( aPal.hairline, 1 ) );
        aDc.DrawLine( aRect.x, aRect.GetBottom(), aRect.GetRight(), aRect.GetBottom() );
    }

    void drawItemRow( wxDC&                     aDc,
                      wxGraphicsContext*        aGc,
                      const wxRect&             aRect,
                      const EcoColumns&         aCols,
                      const EcoEntry&           aEntry,
                      bool                      aSelected,
                      const LIXTEEN_UI_PALETTE& aPal ) const
    {
        const bool showSubLine = ( aEntry.validateState == EcoValidateState::Failed ||
                                   aEntry.validateState == EcoValidateState::Warning ||
                                   aEntry.executeState == EcoExecuteState::Failed ) &&
                                 !aEntry.runtimeDetail.IsEmpty();

        const int primaryMidY = showSubLine ? ( aRect.y + FromDIP( LixteenScaleUiDip( 18 ) ) )
                                            : ( aRect.y + aRect.height / 2 );

        // 1) Checkbox
        const int cbSize = FromDIP( 15 );
        const wxRect cbRect( aRect.x + aCols.xCheck + FromDIP( 4 ),
                             primaryMidY - cbSize / 2,
                             cbSize, cbSize );
        drawTriCheckbox( aDc, aGc, cbRect, aEntry.checked ? 1 : 0, aPal );

        // 2) Category pill tag
        wxColour tagBg, tagFg;
        ecoCategoryColors( aEntry.item.category, aPal, tagBg, tagFg );
        if( !aEntry.checked )
        {
            tagBg = aPal.pillSlotBg;
            tagFg = aPal.textSecondary;
        }
        const wxString tagTxt = ecoCategoryShortTag( aEntry.item.category );
        aDc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_SEMIBOLD, -1.4 ) );
        wxCoord ttw = 0, tth = 0;
        aDc.GetTextExtent( tagTxt, &ttw, &tth );
        const int pillH = FromDIP( 20 );
        const int pillW = std::min( aCols.wCat - FromDIP( 10 ), ttw + FromDIP( 14 ) );
        const wxRect tagRect( aRect.x + aCols.xCat, primaryMidY - pillH / 2, pillW, pillH );
        drawRoundedBox( aDc, aGc, tagRect, FromDIP( 5 ), tagBg, wxColour() );
        aDc.SetTextForeground( tagFg );
        aDc.DrawText( tagTxt, tagRect.x + ( tagRect.width - ttw ) / 2, primaryMidY - tth / 2 );

        // 3) Reference / target object
        aDc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_SEMIBOLD, -0.4 ) );
        aDc.SetTextForeground( aEntry.checked ? aPal.textPrimary : aPal.textSecondary );
        const wxString refStr = wxControl::Ellipsize( aEntry.item.ref, aDc, wxELLIPSIZE_END,
                                                      aCols.wRef - FromDIP( 8 ) );
        wxCoord rw = 0, rh = 0;
        aDc.GetTextExtent( refStr, &rw, &rh );
        aDc.DrawText( refStr, aRect.x + aCols.xRef, primaryMidY - rh / 2 );

        // 4) Summary + optional second-line failure reason
        aDc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.4 ) );
        aDc.SetTextForeground( aEntry.checked ? aPal.textPrimary : aPal.textSecondary );
        const wxString descStr = wxControl::Ellipsize( aEntry.item.summary, aDc, wxELLIPSIZE_END,
                                                       aCols.wDesc - FromDIP( 12 ) );
        wxCoord dw = 0, dh = 0;
        aDc.GetTextExtent( descStr, &dw, &dh );
        aDc.DrawText( descStr, aRect.x + aCols.xDesc, primaryMidY - dh / 2 );

        if( showSubLine )
        {
            const bool isFail = ( aEntry.validateState == EcoValidateState::Failed ||
                                  aEntry.executeState == EcoExecuteState::Failed );
            aDc.SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -1.2 ) );
            aDc.SetTextForeground( isFail ? aPal.accentRedSoftFg : aPal.accentAmberSoftFg );
            const wxString reasonStr = wxControl::Ellipsize( aEntry.runtimeDetail, aDc, wxELLIPSIZE_END,
                                                             aCols.wDesc + aCols.wVal - FromDIP( 16 ) );
            const int subY = std::max( aRect.y + FromDIP( 30 ), primaryMidY + dh / 2 + FromDIP( 4 ) );
            aDc.DrawText( reasonStr, aRect.x + aCols.xDesc, subY );
        }

        // 5) Validate Status Column (🟢 green pass / 🔴 red fail / 🟡 warning / ⚪ pending or skipped)
        {
            const int dotR = FromDIP( 4.5 );
            const int dotX = aRect.x + aCols.xVal + FromDIP( 6 );
            wxString  vText;
            wxColour  vDot = aPal.textSecondary;
            wxColour  vFg  = aPal.textSecondary;
            bool      hollow = false;

            if( !aEntry.checked )
            {
                vText  = wxString::FromUTF8( "已跳过" );
                vDot   = aPal.hairline;
                vFg    = aPal.textSecondary;
                hollow = true;
            }
            else
            {
                switch( aEntry.validateState )
                {
                case EcoValidateState::Pending:
                    vText  = wxString::FromUTF8( "待审查" );
                    vDot   = aPal.textSecondary;
                    vFg    = aPal.textSecondary;
                    hollow = true;
                    break;
                case EcoValidateState::Passed:
                    vText  = wxString::FromUTF8( "审查通过" );
                    vDot   = aPal.accentGreen;
                    vFg    = aPal.accentGreenSoftFg;
                    break;
                case EcoValidateState::Warning:
                    vText  = wxString::FromUTF8( "警告通过" );
                    vDot   = aPal.accentAmber;
                    vFg    = aPal.accentAmberSoftFg;
                    break;
                case EcoValidateState::Failed:
                    vText  = wxString::FromUTF8( "不通过" );
                    vDot   = aPal.accentRed;
                    vFg    = aPal.accentRedSoftFg;
                    break;
                }
            }

            drawFilledDot( aDc, aGc, dotX, primaryMidY, dotR, vDot, hollow );
            aDc.SetFont( LixteenMakeUiFont(
                    ( aEntry.validateState == EcoValidateState::Failed && aEntry.checked )
                            ? wxFONTWEIGHT_SEMIBOLD
                            : wxFONTWEIGHT_NORMAL,
                    -0.8 ) );
            aDc.SetTextForeground( vFg );
            wxCoord vw = 0, vh = 0;
            aDc.GetTextExtent( vText, &vw, &vh );
            aDc.DrawText( vText, dotX + dotR + FromDIP( 6 ), primaryMidY - vh / 2 );
        }

        // 6) Execute / Sync Result Column
        {
            const int dotR = FromDIP( 4 );
            const int baseX = aRect.x + aCols.xSync + FromDIP( 2 );
            wxString  sText;
            wxColour  sFg = aPal.textSecondary;
            bool      drawDot = false;
            wxColour  sDot;

            if( !aEntry.checked )
            {
                sText = wxString::FromUTF8( "—" );
            }
            else
            {
                switch( aEntry.executeState )
                {
                case EcoExecuteState::NotRun:
                    sText = wxString::FromUTF8( "待同步" );
                    break;
                case EcoExecuteState::Synced:
                    sText   = wxString::FromUTF8( "已同步" );
                    sFg     = aPal.accentGreenSoftFg;
                    sDot    = aPal.accentGreen;
                    drawDot = true;
                    break;
                case EcoExecuteState::Failed:
                    sText   = wxString::FromUTF8( "失败" );
                    sFg     = aPal.accentRedSoftFg;
                    sDot    = aPal.accentRed;
                    drawDot = true;
                    break;
                case EcoExecuteState::Skipped:
                    sText = wxString::FromUTF8( "已跳过" );
                    break;
                }
            }

            int tx = baseX;
            if( drawDot )
            {
                drawFilledDot( aDc, aGc, baseX + dotR, primaryMidY, dotR, sDot );
                tx += dotR * 2 + FromDIP( 6 );
            }
            aDc.SetFont( LixteenMakeUiFont( drawDot ? wxFONTWEIGHT_SEMIBOLD : wxFONTWEIGHT_NORMAL, -0.8 ) );
            aDc.SetTextForeground( sFg );
            wxCoord sw = 0, sh = 0;
            aDc.GetTextExtent( sText, &sw, &sh );
            aDc.DrawText( sText, tx, primaryMidY - sh / 2 );
        }

        // Subtle left accent stripe when selected
        if( aSelected )
        {
            aDc.SetBrush( wxBrush( aPal.accentBlue ) );
            aDc.SetPen( *wxTRANSPARENT_PEN );
            aDc.DrawRectangle( aRect.x, aRect.y, FromDIP( 3 ), aRect.height );
        }

        aDc.SetPen( wxPen( aPal.hairline, 1 ) );
        aDc.DrawLine( aRect.x, aRect.GetBottom(), aRect.GetRight(), aRect.GetBottom() );
    }

    void onLeftDown( wxMouseEvent& aEvent )
    {
        const int hit = VirtualHitTest( aEvent.GetPosition().y );
        if( hit == wxNOT_FOUND || static_cast<size_t>( hit ) >= m_rows.size() )
        {
            aEvent.Skip();
            return;
        }

        const DisplayRow& row = m_rows[ static_cast<size_t>( hit ) ];
        if( row.kind == RowKind::EmptyState )
            return;

        if( row.kind == RowKind::GroupHeader )
        {
            m_owner->toggleCategoryChecked( row.category );
            return;
        }

        SetSelection( hit );
        m_owner->selectEntry( static_cast<int>( row.entryIndex ) );

        const EcoColumns cols = computeEcoColumns( GetClientSize().GetWidth(), this );
        if( aEvent.GetPosition().x <= cols.xCat )
        {
            m_owner->toggleEntryChecked( row.entryIndex );
            return;
        }
        SetFocus();
    }

    void onLeftDClick( wxMouseEvent& aEvent )
    {
        const int hit = VirtualHitTest( aEvent.GetPosition().y );
        if( hit == wxNOT_FOUND || static_cast<size_t>( hit ) >= m_rows.size() )
            return;

        const DisplayRow& row = m_rows[ static_cast<size_t>( hit ) ];
        if( row.kind == RowKind::Item )
        {
            m_owner->toggleEntryChecked( row.entryIndex );
        }
        else if( row.kind == RowKind::GroupHeader )
        {
            m_owner->toggleCategoryChecked( row.category );
        }
    }

    void onKeyDown( wxKeyEvent& aEvent )
    {
        if( aEvent.GetKeyCode() == WXK_SPACE )
        {
            const int sel = GetSelection();
            if( sel != wxNOT_FOUND && static_cast<size_t>( sel ) < m_rows.size() )
            {
                const DisplayRow& row = m_rows[ static_cast<size_t>( sel ) ];
                if( row.kind == RowKind::Item )
                    m_owner->toggleEntryChecked( row.entryIndex );
                else if( row.kind == RowKind::GroupHeader )
                    m_owner->toggleCategoryChecked( row.category );
                return;
            }
        }
        aEvent.Skip();
    }

    void onSelectionChanged( wxCommandEvent& )
    {
        const int sel = GetSelection();
        if( sel != wxNOT_FOUND && static_cast<size_t>( sel ) < m_rows.size() )
        {
            const DisplayRow& row = m_rows[ static_cast<size_t>( sel ) ];
            if( row.kind == RowKind::Item )
                m_owner->selectEntry( static_cast<int>( row.entryIndex ) );
            else
                m_owner->selectEntry( -1 );
        }
    }

    void onSize( wxSizeEvent& aEvent )
    {
        if( m_owner && m_owner->m_tableHeader )
            m_owner->m_tableHeader->Refresh( false );
        aEvent.Skip();
    }

    DIALOG_UPDATE_PCB*      m_owner = nullptr;
    std::vector<DisplayRow> m_rows;
};


// ============================================================================
// DIALOG_UPDATE_PCB Implementation
// ============================================================================

DIALOG_UPDATE_PCB::DIALOG_UPDATE_PCB( PCB_EDIT_FRAME* aParent, NETLIST* aNetlist ) :
    DIALOG_UPDATE_PCB_BASE( aParent ),
    m_frame( aParent ),
    m_netlist( aNetlist ),
    m_initialized( false ),
    m_runDragCommand( false )
{
    SetTitle( wxString::FromUTF8( "原理图 → PCB 同步与变更审查 (ECO)" ) );

    m_messagePanel->SetLabel( wxString::FromUTF8( "原始 ECO 详细日志" ) );
    m_messagePanel->SetFileName( Prj().GetProjectPath() + wxT( "report.txt" ) );
    m_messagePanel->SetLazyUpdate( true );
    m_netlist->SortByReference();

    buildSequoiaLayout();
    applySequoiaTheme();

    m_cbApplyDesignBlockLayouts->Enable( m_cbTransferGroups->GetValue() );

    finishDialogSettings();

    const wxSize minSz = FromDIP( wxSize( 860, 560 ) );
    const wxSize prefSz = FromDIP( wxSize( 1020, 690 ) );
    SetMinSize( minSz );
    wxSize curSz = GetSize();
    if( curSz.GetWidth() < prefSz.GetWidth() || curSz.GetHeight() < prefSz.GetHeight() )
    {
        SetSize( wxSize( std::max( curSz.GetWidth(), prefSz.GetWidth() ),
                         std::max( curSz.GetHeight(), prefSz.GetHeight() ) ) );
    }
    CentreOnParent();

    m_initialized = true;
}


DIALOG_UPDATE_PCB::~DIALOG_UPDATE_PCB()
{
    s_ecoDialogAux.erase( this );

    // Scheme C1: never leave unexpected drag/selection state after ECO sync.
    if( m_runDragCommand )
    {
        PCB_SELECTION_TOOL* selTool = m_frame->GetToolManager()->GetTool<PCB_SELECTION_TOOL>();
        PCB_SELECTION&      selection = selTool->GetSelection();

        if( selection.Size() > 0 )
            selection.SetReferencePoint( VECTOR2I( 0, 0 ) );

        KIGFX::VIEW_CONTROLS* controls = m_frame->GetCanvas()->GetViewControls();
        controls->SetCursorPosition( controls->GetMousePosition() );
        m_frame->GetToolManager()->RunAction( PCB_ACTIONS::move );
    }
}


void DIALOG_UPDATE_PCB::buildSequoiaLayout()
{
    // Capture base wxStaticBox containers so we can hide them cleanly after reparenting checkboxes.
    wxWindow* oldSb1 = m_cbRelinkFootprints->GetParent();
    wxWindow* oldSb2 = m_cbUpdateFootprints->GetParent();
    wxWindow* oldSb3 = m_cbUpdateFields->GetParent();

    auto* rootSizer = new wxBoxSizer( wxVERTICAL );

    // 1. Header Bar
    m_headerPanel = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    auto* headerRow = new wxBoxSizer( wxHORIZONTAL );
    auto* titleCol  = new wxBoxSizer( wxVERTICAL );

    auto* titleText = new wxStaticText( m_headerPanel, wxID_ANY,
                                        wxString::FromUTF8( "原理图 → PCB 同步与变更审查 (ECO)" ) );
    titleText->SetFont( LixteenMakeUiFont( wxFONTWEIGHT_BOLD, 2.2 ) );
    auto* subText = new wxStaticText(
            m_headerPanel, wxID_ANY,
            wxString::FromUTF8( "勾选要同步的项目 → 点击「审查变更」验证 🟢/🔴 状态 → 再点击「执行同步」写入 PCB" ) );
    subText->SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.8 ) );

    titleCol->Add( titleText, 0, wxBOTTOM, FromDIP( 2 ) );
    titleCol->Add( subText, 0 );

    m_summaryPanel = new EcoSummaryPanel( m_headerPanel );

    headerRow->Add( titleCol, 1, wxALIGN_CENTER_VERTICAL );
    headerRow->Add( m_summaryPanel, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 12 ) );

    auto* headerPad = new wxBoxSizer( wxVERTICAL );
    headerPad->Add( headerRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 12 ) );
    m_headerPanel->SetSizer( headerPad );
    rootSizer->Add( m_headerPanel, 0, wxEXPAND );

    // 2. Options Card (reparent base checkboxes so ~DIALOG_UPDATE_PCB_BASE Disconnect() remains 100% valid)
    m_optionsCard = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    auto* optOuter = new wxBoxSizer( wxVERTICAL );

    auto* primaryOptRow = new wxBoxSizer( wxHORIZONTAL );
    m_cbUpdateFootprints->Reparent( m_optionsCard );
    m_cbUpdateFootprints->SetLabel( wxString::FromUTF8( "更新已变更封装" ) );

    m_cbUpdateFields->Reparent( m_optionsCard );
    m_cbUpdateFields->SetLabel( wxString::FromUTF8( "更新器件参数/位号/值" ) );

    m_cbDeleteExtraFootprints->Reparent( m_optionsCard );
    m_cbDeleteExtraFootprints->SetLabel( wxString::FromUTF8( "删除原理图多余封装" ) );

    m_cbOverrideLocks->Reparent( m_optionsCard );
    m_cbOverrideLocks->SetLabel( wxString::FromUTF8( "覆盖锁定封装" ) );

    m_cbSyncDiffAndImp = new wxCheckBox( m_optionsCard, wxID_ANY,
                                         wxString::FromUTF8( "同步差分对与自动阻抗规则" ) );
    m_cbSyncDiffAndImp->SetValue( true );
    m_cbSyncDiffAndImp->Bind( wxEVT_CHECKBOX, &DIALOG_UPDATE_PCB::OnOptionChanged, this );

    m_advancedToggleBtn = new wxButton( m_optionsCard, wxID_ANY, wxString::FromUTF8( "高级选项 ▾" ),
                                        wxDefaultPosition, wxDefaultSize );
    SizeEcoToolbarButton( m_advancedToggleBtn, 102 );
    m_advancedToggleBtn->Bind( wxEVT_BUTTON, &DIALOG_UPDATE_PCB::onToggleAdvancedClick, this );

    primaryOptRow->Add( m_cbUpdateFootprints, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
    primaryOptRow->Add( m_cbUpdateFields, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
    primaryOptRow->Add( m_cbDeleteExtraFootprints, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
    primaryOptRow->Add( m_cbOverrideLocks, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
    primaryOptRow->Add( m_cbSyncDiffAndImp, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    primaryOptRow->AddStretchSpacer( 1 );
    primaryOptRow->Add( m_advancedToggleBtn, 0, wxALIGN_CENTER_VERTICAL );

    optOuter->Add( primaryOptRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 9 ) );

    // Collapsible secondary options row
    m_advancedPanel = new wxPanel( m_optionsCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    auto* advRow = new wxBoxSizer( wxHORIZONTAL );

    m_cbRelinkFootprints->Reparent( m_advancedPanel );
    m_cbRelinkFootprints->SetLabel( wxString::FromUTF8( "按位号重新关联封装" ) );

    m_cbTransferGroups->Reparent( m_advancedPanel );
    m_cbTransferGroups->SetLabel( wxString::FromUTF8( "同步符号分组" ) );

    m_cbApplyDesignBlockLayouts->Reparent( m_advancedPanel );
    m_cbApplyDesignBlockLayouts->SetLabel( wxString::FromUTF8( "应用设计块布局" ) );

    m_cbRemoveExtraFields->Reparent( m_advancedPanel );
    m_cbRemoveExtraFields->SetLabel( wxString::FromUTF8( "移除多余封装字段" ) );

    advRow->Add( m_cbRelinkFootprints, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
    advRow->Add( m_cbTransferGroups, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
    advRow->Add( m_cbApplyDesignBlockLayouts, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
    advRow->Add( m_cbRemoveExtraFields, 0, wxALIGN_CENTER_VERTICAL );
    advRow->AddStretchSpacer( 1 );

    auto* advPad = new wxBoxSizer( wxVERTICAL );
    advPad->Add( advRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );
    m_advancedPanel->SetSizer( advPad );
    m_advancedPanel->Hide();

    optOuter->Add( m_advancedPanel, 0, wxEXPAND );
    m_optionsCard->SetSizer( optOuter );
    rootSizer->Add( m_optionsCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

    // Hide now-empty base wxStaticBoxes
    if( oldSb1 && oldSb1 != this )
    {
        oldSb1->Hide();
        oldSb1->SetSize( 0, 0 );
    }
    if( oldSb2 && oldSb2 != this )
    {
        oldSb2->Hide();
        oldSb2->SetSize( 0, 0 );
    }
    if( oldSb3 && oldSb3 != this )
    {
        oldSb3->Hide();
        oldSb3->SetSize( 0, 0 );
    }

    // 3. Filter & Quick Selection Bar
    m_filterBarPanel = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    auto* filterRow = new wxBoxSizer( wxHORIZONTAL );

    m_selectAllBtn = new wxButton( m_filterBarPanel, wxID_ANY, wxString::FromUTF8( "全选" ),
                                   wxDefaultPosition, wxDefaultSize );
    m_selectNoneBtn = new wxButton( m_filterBarPanel, wxID_ANY, wxString::FromUTF8( "全不选" ),
                                    wxDefaultPosition, wxDefaultSize );
    m_skipFailedBtn = new wxButton( m_filterBarPanel, wxID_ANY, wxString::FromUTF8( "跳过所有红点项" ),
                                    wxDefaultPosition, wxDefaultSize );
    m_toggleLogBtn = new wxButton( m_filterBarPanel, wxID_ANY, wxString::FromUTF8( "详细日志 ▾" ),
                                   wxDefaultPosition, wxDefaultSize );
    SizeEcoToolbarButton( m_selectAllBtn, 68 );
    SizeEcoToolbarButton( m_selectNoneBtn, 80 );
    SizeEcoToolbarButton( m_skipFailedBtn, 118 );
    SizeEcoToolbarButton( m_toggleLogBtn, 102 );
    m_skipFailedBtn->Enable( false );

    m_searchCtrl = new wxTextCtrl( m_filterBarPanel, wxID_ANY, wxEmptyString,
                                   wxDefaultPosition, FromDIP( wxSize( 260, 26 ) ) );
    m_searchCtrl->SetHint( wxString::FromUTF8( "筛选位号 / 封装 / 网络 / 变更说明..." ) );

    m_selectAllBtn->Bind( wxEVT_BUTTON, &DIALOG_UPDATE_PCB::onSelectAllClick, this );
    m_selectNoneBtn->Bind( wxEVT_BUTTON, &DIALOG_UPDATE_PCB::onSelectNoneClick, this );
    m_skipFailedBtn->Bind( wxEVT_BUTTON, &DIALOG_UPDATE_PCB::onSkipFailedClick, this );
    m_toggleLogBtn->Bind( wxEVT_BUTTON, &DIALOG_UPDATE_PCB::onToggleLogClick, this );
    m_searchCtrl->Bind( wxEVT_TEXT, &DIALOG_UPDATE_PCB::onSearchTextChanged, this );

    filterRow->Add( m_selectAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    filterRow->Add( m_selectNoneBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    filterRow->Add( m_skipFailedBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    filterRow->Add( m_toggleLogBtn, 0, wxALIGN_CENTER_VERTICAL );
    filterRow->AddStretchSpacer( 1 );
    filterRow->Add( m_searchCtrl, 0, wxALIGN_CENTER_VERTICAL );

    m_filterBarPanel->SetSizer( filterRow );
    rootSizer->Add( m_filterBarPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    // 4. Main Interactive ECO Review Table Card
    m_tableCard = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    auto* tableSizer = new wxBoxSizer( wxVERTICAL );
    m_ecoList     = new EcoListCtrl( m_tableCard, this );
    m_tableHeader = new EcoHeaderBar( m_tableCard, m_ecoList );
    tableSizer->Add( m_tableHeader, 0, wxEXPAND );
    tableSizer->Add( m_ecoList, 1, wxEXPAND );
    m_tableCard->SetSizer( tableSizer );
    rootSizer->Add( m_tableCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    // 5. Selected Item Detail Strip
    m_detailPanel = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    auto* detailRow = new wxBoxSizer( wxHORIZONTAL );
    m_detailLabel = new wxStaticText( m_detailPanel, wxID_ANY,
                                      wxString::FromUTF8( "点击任意变更项查看完整审查详情；点击左侧复选框可逐项或按分组排除不同步项。" ),
                                      wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END );
    m_detailLabel->SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.8 ) );
    m_uncheckSelectedBtn = new wxButton( m_detailPanel, wxID_ANY, wxString::FromUTF8( "取消勾选此项" ),
                                         wxDefaultPosition, wxDefaultSize );
    SizeEcoToolbarButton( m_uncheckSelectedBtn, 106, 26 );
    m_uncheckSelectedBtn->Bind( wxEVT_BUTTON, &DIALOG_UPDATE_PCB::onUncheckSelectedClick, this );
    m_uncheckSelectedBtn->Hide();

    detailRow->Add( m_detailLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP( 8 ) );
    detailRow->Add( m_uncheckSelectedBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 8 ) );
    m_detailPanel->SetSizer( detailRow );
    rootSizer->Add( m_detailPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );

    // 6. Collapsible Raw KiCad HTML Report Panel (hidden by default)
    m_messagePanel->SetMinSize( FromDIP( wxSize( 400, 140 ) ) );
    m_messagePanel->Hide();
    rootSizer->Add( m_messagePanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    // 7. Footer Action Bar (Independent 「审查变更」 + Independent 「执行同步」 + 「关闭」)
    m_footerPanel = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    auto* footerRow = new wxBoxSizer( wxHORIZONTAL );

    m_footerStatusText = new wxStaticText( m_footerPanel, wxID_ANY, wxEmptyString,
                                           wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END );
    m_footerStatusText->SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.6 ) );

    m_validateBtn = new wxButton( m_footerPanel, wxID_ANY, wxString::FromUTF8( "审查变更" ) );
    m_validateBtn->SetMinSize( FromDIP( wxSize( 106, 32 ) ) );
    m_validateBtn->SetToolTip( wxString::FromUTF8( "试运行检查所有已勾选变更项并显示 🟢 通过 / 🔴 不通过状态（不修改 PCB）" ) );
    m_validateBtn->Bind( wxEVT_BUTTON, &DIALOG_UPDATE_PCB::onValidateClick, this );

    m_sdbSizer1OK->Reparent( m_footerPanel );
    m_sdbSizer1OK->SetLabel( wxString::FromUTF8( "执行同步" ) );
    m_sdbSizer1OK->SetMinSize( FromDIP( wxSize( 110, 32 ) ) );
    m_sdbSizer1OK->SetToolTip( wxString::FromUTF8( "仅将已勾选的变更项同步写入 PCB" ) );

    m_sdbSizer1Cancel->Reparent( m_footerPanel );
    m_sdbSizer1Cancel->SetLabel( wxString::FromUTF8( "关闭" ) );
    m_sdbSizer1Cancel->SetMinSize( FromDIP( wxSize( 84, 32 ) ) );

    footerRow->Add( m_footerStatusText, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );
    footerRow->Add( m_validateBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    footerRow->Add( m_sdbSizer1OK, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    footerRow->Add( m_sdbSizer1Cancel, 0, wxALIGN_CENTER_VERTICAL );

    auto* footerPad = new wxBoxSizer( wxVERTICAL );
    footerPad->Add( footerRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 12 ) );
    m_footerPanel->SetSizer( footerPad );
    rootSizer->Add( m_footerPanel, 0, wxEXPAND | wxTOP, FromDIP( 4 ) );

    SetSizer( rootSizer, true );
    Layout();
}


void DIALOG_UPDATE_PCB::applySequoiaTheme()
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    LixteenApplyWindowChromeTheme( this );
    LixteenApplyRecursiveDialogTheme( this, true );

    SetBackgroundColour( pal.surfaceBg );
    if( m_headerPanel )
        m_headerPanel->SetBackgroundColour( pal.chromeBg );
    if( m_optionsCard )
        m_optionsCard->SetBackgroundColour( pal.cardBg );
    if( m_advancedPanel )
        m_advancedPanel->SetBackgroundColour( pal.cardBg );
    if( m_filterBarPanel )
        m_filterBarPanel->SetBackgroundColour( pal.surfaceBg );
    if( m_tableCard )
        m_tableCard->SetBackgroundColour( pal.surfaceBg );
    if( m_ecoList )
        m_ecoList->SetBackgroundColour( pal.surfaceBg );
    if( m_detailPanel )
        m_detailPanel->SetBackgroundColour( pal.subBarBg );
    if( m_detailLabel )
        m_detailLabel->SetForegroundColour( pal.textSecondary );
    if( m_footerPanel )
        m_footerPanel->SetBackgroundColour( pal.chromeBg );
    if( m_footerStatusText )
        m_footerStatusText->SetForegroundColour( pal.textSecondary );
}


void DIALOG_UPDATE_PCB::PerformUpdate( bool aDryRun )
{
    if( aDryRun )
        discoverEcoChanges();
    else
        runSyncExecution();
}


void DIALOG_UPDATE_PCB::discoverEcoChanges()
{
    m_messagePanel->Clear();
    REPORTER& reporter = m_messagePanel->Reporter();

    m_runDragCommand = false;
    m_hasValidated   = false;
    m_hasSynced      = false;

    m_netlist->SetFindByTimeStamp( !m_cbRelinkFootprints->GetValue() );
    m_netlist->SetReplaceFootprints( m_cbUpdateFootprints->GetValue() );

    BOARD_NETLIST_UPDATER updater( m_frame, m_frame->GetBoard() );
    updater.SetReporter( &reporter );
    updater.SetIsDryRun( true );
    updater.SetLookupByTimestamp( !m_cbRelinkFootprints->GetValue() );
    updater.SetDeleteUnusedFootprints( m_cbDeleteExtraFootprints->GetValue() );
    updater.SetReplaceFootprints( m_cbUpdateFootprints->GetValue() );
    updater.SetTransferGroups( m_cbTransferGroups->GetValue() );
    updater.SetApplyDesignBlockLayouts( m_cbApplyDesignBlockLayouts->GetValue() );
    updater.SetOverrideLocks( m_cbOverrideLocks->GetValue() );
    updater.SetUpdateFields( m_cbUpdateFields->GetValue() );
    updater.SetRemoveExtraFields( m_cbRemoveExtraFields->GetValue() );
    updater.SetCollectEcoItems( true );
    updater.SetExcludedEcoIds( nullptr );
    updater.UpdateNetlist( *m_netlist );

    m_messagePanel->Flush( true );

    m_entries.clear();
    const auto& rawItems = updater.GetEcoItems();
    m_entries.reserve( rawItems.size() + 1 );

    EcoDialogSessionAux& aux = s_ecoDialogAux[this];
    aux.autoNoOpFieldIds.clear();
    const bool lookupByTs   = !m_cbRelinkFootprints->GetValue();
    const bool removeExtras = m_cbRemoveExtraFields->GetValue();

    for( const LIXTEEN_ECO_CHANGE_ITEM& item : rawItems )
    {
        // Suppress idempotent empty-description / whitespace-identical custom field diffs so repeated F8 is clean!
        if( IsNoOpFieldMetadataEcoItem( m_frame->GetBoard(), m_netlist, lookupByTs, removeExtras, item ) )
        {
            aux.autoNoOpFieldIds.insert( item.id );
            continue;
        }

        // Default low-priority bulk custom-property/description metadata updates ("upd_fields:") to unchecked
        // on initial discovery so engineers explicitly opt in before overwriting 300+ PCB metadata fields!
        if( IsBulkFieldMetadataEcoId( item.id ) && aux.seenLowPriorityMetadataIds.insert( item.id ).second )
            m_userExcludedIds.insert( item.id );

        EcoEntry entry;
        entry.item          = item;
        entry.checked       = ( m_userExcludedIds.count( item.id ) == 0 );
        entry.validateState = EcoValidateState::Pending;
        entry.executeState  = EcoExecuteState::NotRun;
        entry.runtimeDetail = item.detail;
        m_entries.push_back( std::move( entry ) );
    }

    // Only append the auxiliary diff-pair / impedance rule entry when structural/net changes exist or
    // actual diff-pair nets are present on the schematic/board (avoiding perpetual dirty loop on empty/clean sync).
    const auto dpPreview = EvaluateDiffAndImpedanceEcoState( m_frame->GetBoard(), m_frame->Prj(), m_netlist );
    if( m_cbSyncDiffAndImp && m_cbSyncDiffAndImp->GetValue() &&
        ( !m_entries.empty() || dpPreview.diffPairCount > 0 ) )
    {
        EcoEntry ruleEntry;
        ruleEntry.item.id       = kDiffAndImpedanceEcoId;
        ruleEntry.item.category = LIXTEEN_ECO_CATEGORY::RULES_AND_DIFFPAIRS;
        ruleEntry.item.ref      = wxString::FromUTF8( "规则/阻抗" );
        ruleEntry.item.summary  = wxString::FromUTF8( "同步原理图差分对约束与叠构自动阻抗线宽规则" );
        ruleEntry.item.detail   = dpPreview.detail;
        ruleEntry.item.passed   = ( dpPreview.state != EcoValidateState::Failed );
        ruleEntry.item.warning  = ( dpPreview.state == EcoValidateState::Warning );
        ruleEntry.checked       = ( m_userExcludedIds.count( kDiffAndImpedanceEcoId ) == 0 );
        ruleEntry.validateState = EcoValidateState::Pending;
        ruleEntry.executeState  = EcoExecuteState::NotRun;
        ruleEntry.runtimeDetail = ruleEntry.item.detail;
        m_entries.push_back( std::move( ruleEntry ) );
    }

    m_selectedEntryIndex = m_entries.empty() ? -1 : 0;
    rebuildVisibleRows();
    refreshSummaryAndFooter();
    updateDetailStrip();

    if( m_sdbSizer1OK )
        m_sdbSizer1OK->Enable( !m_entries.empty() );
    if( m_validateBtn )
    {
        m_validateBtn->Enable( !m_entries.empty() );
        m_validateBtn->SetDefault();
    }
}


void DIALOG_UPDATE_PCB::runValidation()
{
    m_messagePanel->Clear();
    REPORTER& reporter = m_messagePanel->Reporter();

    std::unordered_set<std::string> excludedIds = s_ecoDialogAux[this].autoNoOpFieldIds;
    for( const EcoEntry& entry : m_entries )
    {
        if( !entry.checked )
            excludedIds.insert( entry.item.id );
    }

    m_netlist->SetFindByTimeStamp( !m_cbRelinkFootprints->GetValue() );
    m_netlist->SetReplaceFootprints( m_cbUpdateFootprints->GetValue() );

    BOARD_NETLIST_UPDATER updater( m_frame, m_frame->GetBoard() );
    updater.SetReporter( &reporter );
    updater.SetIsDryRun( true );
    updater.SetLookupByTimestamp( !m_cbRelinkFootprints->GetValue() );
    updater.SetDeleteUnusedFootprints( m_cbDeleteExtraFootprints->GetValue() );
    updater.SetReplaceFootprints( m_cbUpdateFootprints->GetValue() );
    updater.SetTransferGroups( m_cbTransferGroups->GetValue() );
    updater.SetApplyDesignBlockLayouts( m_cbApplyDesignBlockLayouts->GetValue() );
    updater.SetOverrideLocks( m_cbOverrideLocks->GetValue() );
    updater.SetUpdateFields( m_cbUpdateFields->GetValue() );
    updater.SetRemoveExtraFields( m_cbRemoveExtraFields->GetValue() );
    updater.SetCollectEcoItems( true );
    updater.SetExcludedEcoIds( &excludedIds );
    updater.UpdateNetlist( *m_netlist );

    m_messagePanel->Flush( true );

    std::unordered_map<std::string, const LIXTEEN_ECO_CHANGE_ITEM*> valById;
    const auto& valItems = updater.GetEcoItems();
    valById.reserve( valItems.size() );
    for( const LIXTEEN_ECO_CHANGE_ITEM& item : valItems )
        valById[ item.id ] = &item;

    int firstFailIdx = -1;
    for( size_t i = 0; i < m_entries.size(); ++i )
    {
        EcoEntry& entry = m_entries[ i ];
        if( !entry.checked )
        {
            entry.validateState = EcoValidateState::Pending;
            continue;
        }

        if( entry.item.id == kDiffAndImpedanceEcoId )
        {
            const auto dpRep    = EvaluateDiffAndImpedanceEcoState( m_frame->GetBoard(), m_frame->Prj(), m_netlist );
            entry.validateState = dpRep.state;
            entry.runtimeDetail = dpRep.detail;
            if( entry.validateState == EcoValidateState::Failed && firstFailIdx < 0 )
                firstFailIdx = static_cast<int>( i );
            continue;
        }

        auto it = valById.find( entry.item.id );
        if( it != valById.end() )
        {
            const LIXTEEN_ECO_CHANGE_ITEM* v = it->second;
            if( !v->passed )
            {
                entry.validateState = EcoValidateState::Failed;
                if( firstFailIdx < 0 )
                    firstFailIdx = static_cast<int>( i );
            }
            else if( v->warning )
            {
                entry.validateState = EcoValidateState::Warning;
            }
            else
            {
                entry.validateState = EcoValidateState::Passed;
            }
            entry.runtimeDetail = v->detail;
        }
        else
        {
            // Item may have been superseded by an excluded parent (e.g., unchecked new footprint)
            if( !entry.item.passed )
            {
                entry.validateState = EcoValidateState::Failed;
                if( firstFailIdx < 0 )
                    firstFailIdx = static_cast<int>( i );
            }
            else
            {
                entry.validateState = EcoValidateState::Passed;
            }
            entry.runtimeDetail = entry.item.detail;
        }
    }

    m_hasValidated = true;
    rebuildVisibleRows();

    if( firstFailIdx >= 0 )
    {
        m_selectedEntryIndex = firstFailIdx;
        if( m_ecoList )
            m_ecoList->SelectEntryIndex( firstFailIdx );
    }

    refreshSummaryAndFooter();
    updateDetailStrip();

    if( m_sdbSizer1OK )
    {
        m_sdbSizer1OK->Enable( true );
        if( firstFailIdx < 0 )
            m_sdbSizer1OK->SetDefault();
    }
}


void DIALOG_UPDATE_PCB::runSyncExecution()
{
    m_messagePanel->Clear();
    m_messagePanel->SetLabel( wxString::FromUTF8( "已同步到 PCB 的详细日志" ) );
    REPORTER& reporter = m_messagePanel->Reporter();

    std::unordered_set<std::string> excludedIds = s_ecoDialogAux[this].autoNoOpFieldIds;
    bool syncDiffAndImpChecked = false;
    for( const EcoEntry& entry : m_entries )
    {
        if( !entry.checked )
            excludedIds.insert( entry.item.id );
        else if( entry.item.id == kDiffAndImpedanceEcoId )
            syncDiffAndImpChecked = true;
    }

    m_runDragCommand = false;
    m_netlist->SetFindByTimeStamp( !m_cbRelinkFootprints->GetValue() );
    m_netlist->SetReplaceFootprints( m_cbUpdateFootprints->GetValue() );

    m_frame->GetToolManager()->DeactivateTool();
    m_frame->GetToolManager()->RunAction( ACTIONS::selectionClear );

    BOARD_NETLIST_UPDATER updater( m_frame, m_frame->GetBoard() );
    updater.SetReporter( &reporter );
    updater.SetIsDryRun( false );
    updater.SetLookupByTimestamp( !m_cbRelinkFootprints->GetValue() );
    updater.SetDeleteUnusedFootprints( m_cbDeleteExtraFootprints->GetValue() );
    updater.SetReplaceFootprints( m_cbUpdateFootprints->GetValue() );
    updater.SetTransferGroups( m_cbTransferGroups->GetValue() );
    updater.SetApplyDesignBlockLayouts( m_cbApplyDesignBlockLayouts->GetValue() );
    updater.SetOverrideLocks( m_cbOverrideLocks->GetValue() );
    updater.SetUpdateFields( m_cbUpdateFields->GetValue() );
    updater.SetRemoveExtraFields( m_cbRemoveExtraFields->GetValue() );
    updater.SetCollectEcoItems( true );
    updater.SetExcludedEcoIds( &excludedIds );
    updater.UpdateNetlist( *m_netlist );

    m_messagePanel->Flush( true );

    m_frame->OnNetlistChanged( updater, &m_runDragCommand );

    bool     diffImpExecOk     = false;
    bool     diffImpExecWarn   = false;
    wxString diffImpExecDetail;

    if( syncDiffAndImpChecked && m_cbSyncDiffAndImp && m_cbSyncDiffAndImp->GetValue() )
    {
        if( !m_frame->GetBoard() || m_frame->Prj().IsNullProject() )
        {
            diffImpExecOk     = false;
            diffImpExecDetail = wxString::FromUTF8( "同步失败：未关联有效工程文件（.kicad_pro），无法写入差分对与阻抗规则" );
        }
        else
        {
            try
            {
                std::vector<std::string> dpLogs;
                const int dpSynced = LixteenSyncSchematicDiffPairsToBoard(
                        m_frame->GetBoard(), m_frame->Prj(), &dpLogs );
                if( dpSynced > 0 )
                {
                    for( const std::string& line : dpLogs )
                        reporter.Report( wxString::FromUTF8( line ), RPT_SEVERITY_ACTION );
                    m_messagePanel->Flush( true );
                }

                std::vector<std::string> impLogs;
                const int impApplied = LixteenApplyProjectAutoImpedanceRules(
                        m_frame->GetBoard(), m_frame->Prj(), false, &impLogs );

                if( dpSynced < 0 || impApplied < 0 )
                {
                    diffImpExecOk     = false;
                    diffImpExecDetail = wxString::FromUTF8( "同步失败：差分对或叠构自动阻抗规则写入异常" );
                }
                else
                {
                    const auto postRep = EvaluateDiffAndImpedanceEcoState(
                            m_frame->GetBoard(), m_frame->Prj(), m_netlist );
                    diffImpExecOk   = ( postRep.state != EcoValidateState::Failed );
                    diffImpExecWarn = ( postRep.state == EcoValidateState::Warning );
                    if( diffImpExecWarn )
                    {
                        diffImpExecDetail = postRep.detail;
                    }
                    else
                    {
                        diffImpExecDetail = wxString::Format(
                                wxString::FromUTF8( "已同步 %d 对差分约束与 %d 条叠构自动阻抗规则" ),
                                std::max( dpSynced, postRep.constrainedPairs ),
                                std::max( 0, impApplied ) );
                    }
                }
            }
            catch( ... )
            {
                diffImpExecOk     = false;
                diffImpExecDetail = wxString::FromUTF8( "同步失败：执行差分对与阻抗规则更新时发生异常" );
            }
        }
    }

    if( m_cbApplyDesignBlockLayouts->GetValue() )
    {
        TOOL_MANAGER*       toolMgr = m_frame->GetToolManager();
        PCB_SELECTION_TOOL* selTool = toolMgr->GetTool<PCB_SELECTION_TOOL>();

        for( PCB_GROUP* group : updater.GetAddedGroups() )
        {
            if( !group->HasDesignBlockLink() )
                continue;

            toolMgr->RunAction( ACTIONS::selectionClear );
            selTool->select( group );
            toolMgr->RunAction( PCB_ACTIONS::applyDesignBlockLayout );
        }
    }

    // Scheme C1: ensure zero leftover auto-selection and zero surprise drag after ECO sync.
    m_frame->GetToolManager()->RunAction( ACTIONS::selectionClear );
    m_runDragCommand = false;

    std::unordered_map<std::string, const LIXTEEN_ECO_CHANGE_ITEM*> execById;
    const auto& execItems = updater.GetEcoItems();
    execById.reserve( execItems.size() );
    for( const LIXTEEN_ECO_CHANGE_ITEM& item : execItems )
        execById[ item.id ] = &item;

    for( EcoEntry& entry : m_entries )
    {
        if( !entry.checked )
        {
            entry.executeState = EcoExecuteState::Skipped;
            continue;
        }

        if( entry.item.id == kDiffAndImpedanceEcoId )
        {
            if( !diffImpExecOk )
            {
                entry.validateState = EcoValidateState::Failed;
                entry.executeState  = EcoExecuteState::Failed;
            }
            else if( diffImpExecWarn )
            {
                entry.validateState = EcoValidateState::Warning;
                entry.executeState  = EcoExecuteState::Synced;
            }
            else
            {
                entry.validateState = EcoValidateState::Passed;
                entry.executeState  = EcoExecuteState::Synced;
            }
            entry.runtimeDetail = diffImpExecDetail;
            continue;
        }

        auto it = execById.find( entry.item.id );
        if( it != execById.end() && !it->second->passed )
        {
            entry.validateState = EcoValidateState::Failed;
            entry.executeState  = EcoExecuteState::Failed;
            entry.runtimeDetail = it->second->detail;
        }
        else
        {
            if( entry.validateState == EcoValidateState::Pending )
                entry.validateState = EcoValidateState::Passed;
            entry.executeState = EcoExecuteState::Synced;
        }
    }

    m_hasValidated = true;
    m_hasSynced    = true;

    rebuildVisibleRows();
    refreshSummaryAndFooter();
    updateDetailStrip();

    m_sdbSizer1Cancel->SetDefault();
    m_sdbSizer1OK->Enable( false );
}


void DIALOG_UPDATE_PCB::rebuildVisibleRows()
{
    if( !m_ecoList )
        return;

    const wxString filterRaw = m_searchCtrl ? m_searchCtrl->GetValue().Trim( true ).Trim( false ).Lower() : wxString();

    static constexpr std::array<LIXTEEN_ECO_CATEGORY, 7> kCategoryOrder = {{
        LIXTEEN_ECO_CATEGORY::ADD_FOOTPRINT,
        LIXTEEN_ECO_CATEGORY::REPLACE_FOOTPRINT,
        LIXTEEN_ECO_CATEGORY::UPDATE_PARAMETERS,
        LIXTEEN_ECO_CATEGORY::CHANGE_PAD_NET,
        LIXTEEN_ECO_CATEGORY::UPDATE_ZONE_NET,
        LIXTEEN_ECO_CATEGORY::DELETE_FOOTPRINT,
        LIXTEEN_ECO_CATEGORY::RULES_AND_DIFFPAIRS
    }};

    std::vector<EcoListCtrl::DisplayRow> rows;

    for( LIXTEEN_ECO_CATEGORY cat : kCategoryOrder )
    {
        std::vector<size_t> matched;
        int checkedCnt = 0;
        int passedCnt  = 0;
        int failedCnt  = 0;

        for( size_t i = 0; i < m_entries.size(); ++i )
        {
            const EcoEntry& e = m_entries[ i ];
            if( e.item.category != cat )
                continue;

            if( !filterRaw.IsEmpty() )
            {
                wxString haystack = ( e.item.ref + wxS( " " ) + e.item.summary + wxS( " " ) +
                                      e.runtimeDetail + wxS( " " ) + ecoCategoryTitle( cat ) ).Lower();
                if( haystack.Find( filterRaw ) == wxNOT_FOUND )
                    continue;
            }

            matched.push_back( i );
            if( e.checked )
            {
                ++checkedCnt;
                if( e.validateState == EcoValidateState::Passed || e.validateState == EcoValidateState::Warning )
                    ++passedCnt;
                else if( e.validateState == EcoValidateState::Failed )
                    ++failedCnt;
            }
        }

        if( matched.empty() )
            continue;

        EcoListCtrl::DisplayRow hdr;
        hdr.kind         = EcoListCtrl::RowKind::GroupHeader;
        hdr.category     = cat;
        hdr.groupTotal   = static_cast<int>( matched.size() );
        hdr.groupChecked = checkedCnt;
        hdr.groupPassed  = passedCnt;
        hdr.groupFailed  = failedCnt;
        rows.push_back( std::move( hdr ) );

        for( size_t idx : matched )
        {
            EcoListCtrl::DisplayRow r;
            r.kind       = EcoListCtrl::RowKind::Item;
            r.category   = cat;
            r.entryIndex = idx;
            rows.push_back( std::move( r ) );
        }
    }

    if( rows.empty() )
    {
        EcoListCtrl::DisplayRow emptyRow;
        emptyRow.kind = EcoListCtrl::RowKind::EmptyState;
        if( m_entries.empty() )
        {
            emptyRow.emptyTitle = wxString::FromUTF8( "原理图与 PCB 已完全一致，无待同步变更" );
            emptyRow.emptySub   = wxString::FromUTF8( "可切换上方「删除原理图多余封装」等选项检查额外差异。" );
        }
        else
        {
            emptyRow.emptyTitle = wxString::FromUTF8( "未找到匹配筛选条件的同步项" );
            emptyRow.emptySub   = wxString::FromUTF8( "清空右上角搜索框即可恢复显示全部变更项。" );
        }
        rows.push_back( std::move( emptyRow ) );
    }

    m_ecoList->SetRows( std::move( rows ) );
    if( m_selectedEntryIndex >= 0 )
        m_ecoList->SelectEntryIndex( m_selectedEntryIndex );
}


DIALOG_UPDATE_PCB::EcoSummaryStats DIALOG_UPDATE_PCB::computeStats() const
{
    EcoSummaryStats st;
    st.total        = static_cast<int>( m_entries.size() );
    st.hasValidated = m_hasValidated;
    st.hasSynced    = m_hasSynced;

    for( const EcoEntry& e : m_entries )
    {
        if( !e.checked )
            continue;

        ++st.checked;
        switch( e.validateState )
        {
        case EcoValidateState::Pending: ++st.pending; break;
        case EcoValidateState::Passed:  ++st.passed;  break;
        case EcoValidateState::Warning: ++st.warning; break;
        case EcoValidateState::Failed:  ++st.failed;  break;
        }
        if( e.executeState == EcoExecuteState::Synced )
            ++st.synced;
        else if( e.executeState == EcoExecuteState::Failed )
            ++st.syncFailed;
    }
    return st;
}


void DIALOG_UPDATE_PCB::refreshSummaryAndFooter()
{
    const EcoSummaryStats st = computeStats();

    if( m_summaryPanel )
        m_summaryPanel->SetStats( st );

    if( m_skipFailedBtn )
        m_skipFailedBtn->Enable( st.hasValidated && st.failed > 0 );

    if( m_footerStatusText )
    {
        wxString status;
        if( st.total == 0 )
        {
            status = wxString::FromUTF8( "原理图与 PCB 当前完全一致，无需同步。" );
        }
        else if( st.hasSynced )
        {
            if( st.syncFailed > 0 )
            {
                status = wxString::Format(
                        wxString::FromUTF8( "同步完成：成功 %d 项，失败 %d 项（请查看红点详情后处理）。" ),
                        st.synced, st.syncFailed );
            }
            else
            {
                status = wxString::Format(
                        wxString::FromUTF8( "同步完成：已将 %d 项变更写入 PCB（未自动全选或拖拽，保持画布洁净）。" ),
                        st.synced );
            }
        }
        else if( st.checked == 0 )
        {
            status = wxString::FromUTF8( "当前未勾选任何变更项，请在上方列表勾选需要同步的条目。" );
        }
        else if( !st.hasValidated || st.pending > 0 )
        {
            status = wxString::Format(
                    wxString::FromUTF8( "共发现 %d 项变更（已勾选 %d 项，%d 项待审查）· 建议先点「审查变更」" ),
                    st.total, st.checked, st.pending );
        }
        else if( st.failed > 0 )
        {
            status = wxString::Format(
                    wxString::FromUTF8( "审查完成：%d 项通过，%d 项不通过（红点）· 可取消勾选失败项后同步" ),
                    st.passed + st.warning, st.failed );
        }
        else
        {
            status = wxString::Format(
                    wxString::FromUTF8( "审查完成（%d 项通过）· 预检无拓扑冲突 · 请核对已勾选项后执行同步" ),
                    st.checked );
        }
        m_footerStatusText->SetLabel( status );
    }
}


void DIALOG_UPDATE_PCB::updateDetailStrip()
{
    if( !m_detailLabel || !m_uncheckSelectedBtn )
        return;

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    if( m_selectedEntryIndex < 0 || static_cast<size_t>( m_selectedEntryIndex ) >= m_entries.size() )
    {
        m_detailLabel->SetForegroundColour( pal.textSecondary );
        m_detailLabel->SetLabel(
                wxString::FromUTF8( "点击任意变更项查看完整审查详情；点击左侧复选框或分组标题可自由选择哪些项不同步。" ) );
        m_uncheckSelectedBtn->Hide();
        if( m_detailPanel )
            m_detailPanel->Layout();
        return;
    }

    const EcoEntry& e = m_entries[ static_cast<size_t>( m_selectedEntryIndex ) ];
    wxString detailText = wxString::Format( wxString::FromUTF8( "[%s] %s  ·  %s" ),
                                            e.item.ref, e.item.summary,
                                            e.runtimeDetail.IsEmpty() ? e.item.detail : e.runtimeDetail );

    const bool isFail = e.checked && ( e.validateState == EcoValidateState::Failed ||
                                       e.executeState == EcoExecuteState::Failed );
    m_detailLabel->SetForegroundColour( isFail ? pal.accentRedSoftFg : pal.textPrimary );
    m_detailLabel->SetLabel( detailText );

    if( isFail )
        m_uncheckSelectedBtn->Show();
    else
        m_uncheckSelectedBtn->Hide();

    if( m_detailPanel )
        m_detailPanel->Layout();
}


void DIALOG_UPDATE_PCB::toggleEntryChecked( size_t aEntryIdx )
{
    if( aEntryIdx >= m_entries.size() )
        return;

    EcoEntry& entry = m_entries[ aEntryIdx ];
    entry.checked   = !entry.checked;
    if( entry.checked )
    {
        m_userExcludedIds.erase( entry.item.id );
        entry.executeState = EcoExecuteState::NotRun;
    }
    else
    {
        m_userExcludedIds.insert( entry.item.id );
        entry.executeState = EcoExecuteState::NotRun;
    }

    if( m_hasSynced && m_sdbSizer1OK )
    {
        m_hasSynced = false;
        m_sdbSizer1OK->Enable( true );
    }

    rebuildVisibleRows();
    refreshSummaryAndFooter();
    updateDetailStrip();
}


void DIALOG_UPDATE_PCB::toggleCategoryChecked( LIXTEEN_ECO_CATEGORY aCategory )
{
    bool anyUnchecked = false;
    for( const EcoEntry& entry : m_entries )
    {
        if( entry.item.category == aCategory && !entry.checked )
        {
            anyUnchecked = true;
            break;
        }
    }

    const bool newState = anyUnchecked;
    for( EcoEntry& entry : m_entries )
    {
        if( entry.item.category != aCategory )
            continue;

        entry.checked      = newState;
        entry.executeState = EcoExecuteState::NotRun;
        if( newState )
            m_userExcludedIds.erase( entry.item.id );
        else
            m_userExcludedIds.insert( entry.item.id );
    }

    if( m_hasSynced && m_sdbSizer1OK )
    {
        m_hasSynced = false;
        m_sdbSizer1OK->Enable( true );
    }

    rebuildVisibleRows();
    refreshSummaryAndFooter();
    updateDetailStrip();
}


void DIALOG_UPDATE_PCB::selectEntry( int aEntryIdx )
{
    m_selectedEntryIndex = aEntryIdx;
    updateDetailStrip();
}


bool DIALOG_UPDATE_PCB::TransferDataToWindow()
{
    m_cbApplyDesignBlockLayouts->Enable( m_cbTransferGroups->GetValue() );
    discoverEcoChanges();
    return true;
}


void DIALOG_UPDATE_PCB::OnOptionChanged( wxCommandEvent& event )
{
    bool transferGroups = m_cbTransferGroups->GetValue();

    if( !transferGroups )
        m_cbApplyDesignBlockLayouts->SetValue( false );

    m_cbApplyDesignBlockLayouts->Enable( transferGroups );

    if( m_initialized )
    {
        discoverEcoChanges();
        if( m_sdbSizer1OK )
            m_sdbSizer1OK->Enable( !m_entries.empty() );
    }
}


void DIALOG_UPDATE_PCB::onValidateClick( wxCommandEvent& )
{
    const EcoSummaryStats st = computeStats();
    if( st.checked == 0 )
    {
        wxMessageDialog dlg( this,
                             wxString::FromUTF8( "当前没有勾选任何变更项，请先在列表中勾选需要审查的项目。" ),
                             wxString::FromUTF8( "变更审查" ),
                             wxOK | wxICON_INFORMATION );
        dlg.ShowModal();
        return;
    }

    runValidation();
}


void DIALOG_UPDATE_PCB::OnUpdateClick( wxCommandEvent& )
{
    // Policy E1:
    // 1) If 0 checked items -> inform user.
    // 2) If unvalidated / pending checked items -> offer "先审查变更" / "跳过审查直接同步" / "取消".
    // 3) If validated with checked red failed items -> offer "仅同步通过项" / "仍强制同步全部" / "取消".
    EcoSummaryStats st = computeStats();

    if( st.checked == 0 )
    {
        wxMessageDialog dlg( this,
                             wxString::FromUTF8( "当前没有勾选任何待同步变更项。\n请先在列表中勾选需要写入 PCB 的变更。" ),
                             wxString::FromUTF8( "执行同步" ),
                             wxOK | wxICON_INFORMATION );
        dlg.ShowModal();
        return;
    }

    if( !st.hasValidated || st.pending > 0 )
    {
        wxMessageDialog dlg(
                this,
                wxString::Format(
                        wxString::FromUTF8( "当前有 %d 项已勾选变更尚未执行审查。\n"
                                            "建议先执行「审查变更」检查封装缺失、引脚不匹配与锁定冲突（绿点/红点），再写入 PCB。" ),
                        st.pending > 0 ? st.pending : st.checked ),
                wxString::FromUTF8( "尚未完成变更审查" ),
                wxYES_NO | wxCANCEL | wxYES_DEFAULT | wxICON_QUESTION );
        dlg.SetYesNoCancelLabels( wxString::FromUTF8( "先审查变更" ),
                                  wxString::FromUTF8( "跳过审查直接同步" ),
                                  wxString::FromUTF8( "取消" ) );

        const int rc = dlg.ShowModal();
        if( rc == wxID_YES )
        {
            runValidation();
            return;
        }
        if( rc != wxID_NO )
            return;
    }
    else if( st.failed > 0 )
    {
        const int passCount = st.checked - st.failed;
        wxMessageDialog dlg(
                this,
                wxString::Format(
                        wxString::FromUTF8( "已勾选变更中有 %d 项审查不通过（红点），强制同步可能导致封装缺失或引脚未连接。\n"
                                            "您可以选择仅同步已通过审查的 %d 项，或取消后逐项排查。" ),
                        st.failed, passCount ),
                wxString::FromUTF8( "存在审查不通过项" ),
                wxYES_NO | wxCANCEL | wxYES_DEFAULT | wxICON_WARNING );
        dlg.SetYesNoCancelLabels( wxString::FromUTF8( "仅同步通过项" ),
                                  wxString::FromUTF8( "仍强制同步全部" ),
                                  wxString::FromUTF8( "取消" ) );

        const int rc = dlg.ShowModal();
        if( rc == wxID_YES )
        {
            for( EcoEntry& e : m_entries )
            {
                if( e.checked && e.validateState == EcoValidateState::Failed )
                {
                    e.checked = false;
                    m_userExcludedIds.insert( e.item.id );
                }
            }
            rebuildVisibleRows();
            refreshSummaryAndFooter();
            updateDetailStrip();

            if( computeStats().checked == 0 )
                return;
        }
        else if( rc != wxID_NO )
        {
            return;
        }
    }

    runSyncExecution();
}


void DIALOG_UPDATE_PCB::onSelectAllClick( wxCommandEvent& )
{
    for( EcoEntry& e : m_entries )
    {
        e.checked      = true;
        e.executeState = EcoExecuteState::NotRun;
        m_userExcludedIds.erase( e.item.id );
    }
    if( m_hasSynced && m_sdbSizer1OK )
    {
        m_hasSynced = false;
        m_sdbSizer1OK->Enable( !m_entries.empty() );
    }
    rebuildVisibleRows();
    refreshSummaryAndFooter();
    updateDetailStrip();
}


void DIALOG_UPDATE_PCB::onSelectNoneClick( wxCommandEvent& )
{
    for( EcoEntry& e : m_entries )
    {
        e.checked      = false;
        e.executeState = EcoExecuteState::NotRun;
        m_userExcludedIds.insert( e.item.id );
    }
    if( m_hasSynced && m_sdbSizer1OK )
    {
        m_hasSynced = false;
        m_sdbSizer1OK->Enable( true );
    }
    rebuildVisibleRows();
    refreshSummaryAndFooter();
    updateDetailStrip();
}


void DIALOG_UPDATE_PCB::onSkipFailedClick( wxCommandEvent& )
{
    bool changed = false;
    for( EcoEntry& e : m_entries )
    {
        if( e.checked && e.validateState == EcoValidateState::Failed )
        {
            e.checked = false;
            m_userExcludedIds.insert( e.item.id );
            changed = true;
        }
    }
    if( changed )
    {
        rebuildVisibleRows();
        refreshSummaryAndFooter();
        updateDetailStrip();
    }
}


void DIALOG_UPDATE_PCB::onToggleLogClick( wxCommandEvent& )
{
    m_showRawLog = !m_showRawLog;
    m_messagePanel->Show( m_showRawLog );
    if( m_toggleLogBtn )
    {
        m_toggleLogBtn->SetLabel( m_showRawLog ? wxString::FromUTF8( "收起日志 ▴" )
                                               : wxString::FromUTF8( "详细日志 ▾" ) );
    }
    Layout();
}


void DIALOG_UPDATE_PCB::onToggleAdvancedClick( wxCommandEvent& )
{
    m_showAdvanced = !m_showAdvanced;
    if( m_advancedPanel )
        m_advancedPanel->Show( m_showAdvanced );
    if( m_advancedToggleBtn )
    {
        m_advancedToggleBtn->SetLabel( m_showAdvanced ? wxString::FromUTF8( "收起高级 ▴" )
                                                      : wxString::FromUTF8( "高级选项 ▾" ) );
    }
    Layout();
}


void DIALOG_UPDATE_PCB::onSearchTextChanged( wxCommandEvent& )
{
    rebuildVisibleRows();
}


void DIALOG_UPDATE_PCB::onUncheckSelectedClick( wxCommandEvent& )
{
    if( m_selectedEntryIndex >= 0 && static_cast<size_t>( m_selectedEntryIndex ) < m_entries.size() )
    {
        if( m_entries[ static_cast<size_t>( m_selectedEntryIndex ) ].checked )
            toggleEntryChecked( static_cast<size_t>( m_selectedEntryIndex ) );
    }
}
