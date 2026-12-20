#pragma once

#include <json_common.h>
#include <layer_ids.h>
#include <math/box2.h>
#include <math/vector2d.h>
#include <progress_reporter.h>
#include <view/view_overlay.h>
#include <wx/string.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class BOARD;
class BOARD_ITEM;
class NETINFO_ITEM;
class PCB_EDIT_FRAME;

namespace lixteen::pcb_mail
{

struct LixteenPcbSimOverlayState
{
    std::shared_ptr<KIGFX::VIEW_OVERLAY> overlay;
    std::string                          json_body;
};

class LIXTEEN_PCB_SILENT_PROGRESS_REPORTER : public PROGRESS_REPORTER
{
public:
    void SetNumPhases( int ) override {}
    void AddPhases( int ) override {}
    void BeginPhase( int ) override {}
    void AdvancePhase() override {}
    void AdvancePhase( const wxString& ) override {}
    void Report( const wxString& ) override {}
    void SetCurrentProgress( double ) override {}
    void SetMaxProgress( int ) override {}
    void AdvanceProgress() override {}
    bool KeepRefreshing( bool = false ) override { return true; }
    void SetTitle( const wxString& ) override {}
    bool IsCancelled() const override { return false; }
};

std::unordered_map<const PCB_EDIT_FRAME*, LixteenPcbSimOverlayState>& GetLixteenSimOverlays();

std::string PcbUtf8( const wxString& aStr );

nlohmann::json CollectPcbFabComponentsJson( BOARD* aBoard, const VECTOR2I& aAuxOrigin );

std::unordered_set<const PCB_EDIT_FRAME*>& LixteenAutoHighlightedPcbFrames();

BOX2I ComputePcbTightFocusBBox( const BOARD_ITEM* aItem );

BOX2I PadPcbZoomBox( const BOX2I& aBox );

NETINFO_ITEM* FindPcbNetFlexible( BOARD* aBoard, const wxString& aNetName );

void EnsurePcbItemLayersVisible( PCB_EDIT_FRAME* aFrame, BOARD_ITEM* aItem );

PCB_LAYER_ID ResolvePreferredPcbActiveLayer( BOARD* aBoard, const std::vector<BOARD_ITEM*>& aItems );

void ActivatePcbLayerForJump( PCB_EDIT_FRAME* aFrame, PCB_LAYER_ID aLayer );

void Sync3DViewerFromPcbItems( PCB_EDIT_FRAME* aFrame, const std::vector<BOARD_ITEM*>& aItems,
                               const std::vector<int>& aExtraNetCodes = {},
                               bool aAllowCameraFlip = true );

void EmitLixteenPcbLinkContext( PCB_EDIT_FRAME* aFrame, const std::string& aAction = {} );

}  // namespace lixteen::pcb_mail
