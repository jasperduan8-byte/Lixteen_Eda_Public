#ifndef LIXTEEN_PCB_TEXT_RUNTIME_H
#define LIXTEEN_PCB_TEXT_RUNTIME_H

#include <cstdint>
#include <geometry/eda_angle.h>
#include <gr_basic.h>
#include <layer_ids.h>
#include <math/vector2d.h>
#include <wx/string.h>

class BOARD;
class PCB_BASE_EDIT_FRAME;
class PCB_TEXT;

namespace KIGFX
{
class VIEW;
class VIEW_GROUP;
}

struct LIXTEEN_PCB_TEXT_SESSION
{
    bool                 active            = false;
    PCB_BASE_EDIT_FRAME* frame             = nullptr;
    BOARD*               board             = nullptr;
    PCB_TEXT*            draft             = nullptr;
    KIGFX::VIEW*         view              = nullptr;
    KIGFX::VIEW_GROUP*   previewGroup      = nullptr;
    uint64_t             version           = 1;
    bool                 autoThickness     = false;
    bool                 pendingCancel     = false;

    // Remembered per-session defaults so sequential text placement preserves style.
    bool                 hasSessionDefaults = false;
    wxString             lastText           = wxT( "Text" );
    VECTOR2I             lastSize           = VECTOR2I( 0, 0 );
    int                  lastStrokeWidth    = 0;
    bool                 lastAutoThickness  = false;
    bool                 lastBold           = false;
    bool                 lastItalic         = false;
    bool                 lastKnockout       = false;
    bool                 lastKeepUpright    = true;
    EDA_ANGLE            lastAngle          = ANGLE_0;
    GR_TEXT_H_ALIGN_T    lastHalign         = GR_TEXT_H_ALIGN_LEFT;
    GR_TEXT_V_ALIGN_T    lastValign         = GR_TEXT_V_ALIGN_BOTTOM;
};

LIXTEEN_PCB_TEXT_SESSION& LixteenGetPcbTextSession();

#endif // LIXTEEN_PCB_TEXT_RUNTIME_H
