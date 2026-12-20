#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_PROGRESSIVE_NET_API
#else
#include <kicommon.h>
#define LIXTEEN_PROGRESSIVE_NET_API KICOMMON_API
#endif

#include <cstdint>
#include <vector>

namespace lixteen::pcb
{

enum class NetItemKind
{
    Unknown = 0,
    Track,
    Arc,
    Via,
    Zone,
    Pad
};

struct NetSelectTrack
{
    uint64_t id       = 0;
    int      net_code = 0;
    int      layer_id = 0;
    double   x1_mm    = 0.0;
    double   y1_mm    = 0.0;
    double   x2_mm    = 0.0;
    double   y2_mm    = 0.0;
    double   width_mm = 0.2;
};

struct NetSelectVia
{
    uint64_t         id       = 0;
    int              net_code = 0;
    double           x_mm     = 0.0;
    double           y_mm     = 0.0;
    double           dia_mm   = 0.6;
    std::vector<int> layers;  // Empty means through-hole spanning all copper layers
};

struct NetSelectPad
{
    uint64_t         id        = 0;
    int              net_code  = 0;
    double           x_mm      = 0.0;
    double           y_mm      = 0.0;
    double           radius_mm = 0.4;
    std::vector<int> layers;  // >1 layer indicates THT layer-bridging pad
};

struct NetSelectZone
{
    uint64_t         id           = 0;
    int              net_code     = 0;
    std::vector<int> layers;
    double           min_x_mm     = 0.0;
    double           min_y_mm     = 0.0;
    double           max_x_mm     = 0.0;
    double           max_y_mm     = 0.0;
    bool             is_rule_area = false;
};

struct ProgressiveNetGraph
{
    std::vector<NetSelectTrack> tracks;
    std::vector<NetSelectVia>   vias;
    std::vector<NetSelectPad>   pads;
    std::vector<NetSelectZone>  zones;
};

enum class ProgressiveTabStage
{
    None = 0,
    SameLayerToTransition,  // Track + 1st Tab: expand on same copper layer up to layer-transition via / THT pad
    CrossLayerAndZones      // Track + 2nd Tab (or Via + 1st Tab): expand across layers + same-net copper zones
};

struct ProgressiveTabResult
{
    ProgressiveTabStage   stage       = ProgressiveTabStage::None;
    std::vector<uint64_t> selected_ids;
    int                   net_code    = 0;
    int                   track_count = 0;
    int                   via_count   = 0;
    int                   zone_count  = 0;
    bool                  changed     = false;
};

/// Computes the next progressive Tab selection set for PCB copper items without dimming the board:
/// - Starting from a Via: 1st Tab selects ALL tracks/arcs, vias, and same-net copper zones on that via's net.
/// - Starting from a Track/Arc:
///     1st Tab expands along physically connected same-layer segments up to layer-transition vias/THT pads;
///     2nd Tab crosses layer transitions to include all connected layers' tracks/vias and same-net copper zones.
/// - Starting from a Copper Zone or Pad: selects all tracks/arcs, vias, and same-net copper zones on that net.
LIXTEEN_PROGRESSIVE_NET_API ProgressiveTabResult ComputeProgressiveTabNetSelection(
    const ProgressiveNetGraph&   aGraph,
    const std::vector<uint64_t>& aCurrentSelectedIds,
    NetItemKind                  aSeedKind);

}  // namespace lixteen::pcb
