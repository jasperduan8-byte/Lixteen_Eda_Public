#ifndef LIXTEEN_PCB_DRAW_PRESET_RUNTIME_H
#define LIXTEEN_PCB_DRAW_PRESET_RUNTIME_H

#include <cstdint>
#include <string>

class BOARD;
class PCB_BASE_EDIT_FRAME;

struct LIXTEEN_PCB_DRAW_PRESET_SESSION
{
    // Active mode: "none", "zone_dynamic", "zone_static", "zone_keepout", "zone_cutout", "via"
    std::string          mode              = "none";
    bool                 active            = false;
    PCB_BASE_EDIT_FRAME* frame             = nullptr;
    BOARD*               board             = nullptr;
    uint64_t             version           = 1;

    // Zero-modal Copper / Keepout / Cutout draw preset
    bool                 skipModal         = true;
    std::string          drawShape         = "poly";       // "poly" | "rect" | "circle"
    int                  netCode           = -1;           // -1 = auto pick
    std::string          netName;
    int                  priority          = 0;
    int                  padConnection     = 1;            // 0=Full, 1=Thermal, 2=THT_Thermal, 3=None
    double               clearanceMm       = 0.25;
    bool                 autoFillOnClose   = true;
    bool                 staticSolderMask  = false;        // Soldermask opening for Static Solid Region

    // Keepout / Rule Area semantic presets
    std::string          keepoutPreset     = "all_copper"; // "all_copper" | "active_copper" | "no_route_via" | "no_footprint" | "custom"
    bool                 koAllCuLayers     = true;
    bool                 koNoZones         = true;
    bool                 koNoTracks        = false;
    bool                 koNoVias          = false;
    bool                 koNoPads          = false;
    bool                 koNoFootprints    = false;

    // Free Via placement preset (persists across clicks until changed)
    bool                 viaLockNet        = false;
    int                  viaNetCode        = -1;
    std::string          viaNetName;
    double               viaDiamMm         = 0.50;
    double               viaDrillMm        = 0.30;
    int                  viaType           = 0;            // 0=Through, 1=Blind/Buried, 2=Microvia
    bool                 viaSizeCustom     = false;
};

LIXTEEN_PCB_DRAW_PRESET_SESSION& LixteenGetPcbDrawPresetSession();

#endif  // LIXTEEN_PCB_DRAW_PRESET_RUNTIME_H
