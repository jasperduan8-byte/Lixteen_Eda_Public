#include <lixteen_vector_icons.h>

#include <wx/graphics.h>
#include <wx/image.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{

constexpr double kPi = 3.14159265358979323846;

enum class GlyphKind : std::uint16_t
{
    None = 0,

    // Navigation / Selection / Move / Transform
    Cursor,
    Lasso,
    Move,
    MoveExact,
    Drag,
    RotateCW,
    RotateCCW,
    MirrorH,
    MirrorV,
    AlignLeft,
    AlignRight,
    AlignTop,
    AlignBottom,
    AlignCenter,
    AlignMiddle,
    DistributeH,
    DistributeV,
    Lock,
    Unlock,
    LockToggle,
    Group,
    Ungroup,
    GroupEnter,
    GroupLeave,
    Anchor,

    // PCB Routing / Vias / Copper Zones / Board
    PcbBoard,
    RouteTrack,
    DiffPair,
    TuneLength,
    AddVia,
    AddZone,
    FillZone,
    ClearZone,
    ShowZoneOutline,
    KeepoutZone,
    FlipBoard,
    View3D,
    Export3D,
    SwapLayer,
    Footprint,
    FootprintEditor,
    Pad,
    PadRemove,
    CleanupTracks,
    Ratsnest,
    HideRatsnest,
    ContrastMode,
    LayersStack,
    MeasureRuler,
    Teardrop,
    ArrayPattern,

    // Schematic Symbols / Wires / Labels / Hierarchy
    Schematic,
    AddComponent,
    AddPower,
    DrawWire,
    DrawBus,
    BusEntry,
    NetLabel,
    GlobalLabel,
    HierLabel,
    Junction,
    NoConnect,
    SubSheet,
    EnterSheet,
    LeaveSheet,
    Pin,
    HiddenPin,
    PinTable,
    Annotate,
    NetHighlight,
    CrossProbe,
    BreakWire,
    SliceWire,
    Simulator,
    SimRun,
    SimStop,
    SimProbe,
    BodyStyle,

    // Graphic & Dimension Drawing
    DrawLine,
    DrawPoly,
    DrawRect,
    DrawCircle,
    DrawArc,
    DrawBezier,
    DrawDim,
    DrawText,
    DrawTextBox,
    DrawImage,
    ChamferFillet,
    Table,

    // File / Project / Import / Export / Manufacturing
    NewFile,
    OpenFolder,
    RecentClock,
    Save,
    SaveAs,
    SaveAll,
    ImportDxf,
    ImportProject,
    ExportFile,
    ExportPdf,
    ExportBom,
    ExportGerber,
    ExportNetlist,
    PrintDoc,
    SheetSetup,
    Datasheet,
    Library,
    LibraryTable,
    SyncEco,
    UpdateToPcb,
    UpdateToSch,
    ExitClose,

    // Edit / Clipboard / Search / Zoom / Grid
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    PasteSpecial,
    Duplicate,
    DeleteTrash,
    EditPen,
    Swap,
    FindSearch,
    FindReplace,
    ZoomGeneric,
    ZoomIn,
    ZoomOut,
    ZoomFit,
    ZoomSelection,
    GridMatrix,
    FilterFunnel,

    // Verification / Rules / Tools / Settings / Status
    CheckErc,
    CheckDrc,
    CheckOk,
    CancelX,
    SettingsGear,
    ToolsSliders,
    HotkeysCmd,
    Refresh,
    HelpQuestion,
    InfoCircle,
    UnitRuler,
    RayTracing,
    Axis3D,
    ArrowUp,
    ArrowDown,
    ArrowLeft,
    ArrowRight,
    PlusSign,

    // Git Status Badges
    GitClean,
    GitModified,
    GitAdded,
    GitDeleted,
    GitConflict,
    GitAhead,
    GitBehind
};

struct DuotonePalette
{
    wxColour ink;
    wxColour inkMuted;
    wxColour inkSoft;

    wxColour blue;
    wxColour blueFill;

    wxColour teal;
    wxColour tealFill;

    wxColour green;
    wxColour greenFill;

    wxColour amber;
    wxColour amberFill;

    wxColour indigo;
    wxColour indigoFill;

    wxColour coral;
    wxColour coralFill;
};

wxColour WithAlpha( const wxColour& aCol, unsigned char aAlpha )
{
    return wxColour( aCol.Red(), aCol.Green(), aCol.Blue(), aAlpha );
}

wxColour BlendCol( const wxColour& aA, const wxColour& aB, double aT )
{
    const double t = std::clamp( aT, 0.0, 1.0 );
    auto lerp = [&]( unsigned char x, unsigned char y ) -> unsigned char
    {
        return static_cast<unsigned char>( std::clamp( std::lround( x + ( y - x ) * t ), 0L, 255L ) );
    };
    return wxColour( lerp( aA.Red(), aB.Red() ),
                     lerp( aA.Green(), aB.Green() ),
                     lerp( aA.Blue(), aB.Blue() ),
                     lerp( aA.Alpha(), aB.Alpha() ) );
}

DuotonePalette BuildDuotonePalette( LIXTEEN_THEME_MODE aMode, bool aDisabled )
{
    DuotonePalette p;
    if( aMode == LIXTEEN_THEME_MODE::DARK )
    {
        // macOS Sequoia Dark Pro Studio — luminous, crisp, harmonious
        p.ink      = wxColour( 232, 234, 240 );
        p.inkMuted = wxColour( 152, 158, 170 );
        p.inkSoft  = wxColour( 232, 234, 240, 42 );

        p.blue     = wxColour( 74, 168, 255 );
        p.blueFill = wxColour( 74, 168, 255, 62 );

        p.teal     = wxColour( 66, 214, 238 );
        p.tealFill = wxColour( 66, 214, 238, 58 );

        p.green     = wxColour( 52, 214, 114 );
        p.greenFill = wxColour( 52, 214, 114, 58 );

        p.amber     = wxColour( 255, 166, 43 );
        p.amberFill = wxColour( 255, 166, 43, 62 );

        p.indigo     = wxColour( 168, 138, 255 );
        p.indigoFill = wxColour( 168, 138, 255, 60 );

        p.coral     = wxColour( 255, 96, 92 );
        p.coralFill = wxColour( 255, 96, 92, 60 );
    }
    else if( aMode == LIXTEEN_THEME_MODE::EYECARE )
    {
        // Botanical Sage Eye-Care Studio — gentle warm contrast, zero glare
        p.ink      = wxColour( 36, 56, 43 );
        p.inkMuted = wxColour( 96, 118, 102 );
        p.inkSoft  = wxColour( 36, 56, 43, 30 );

        p.blue     = wxColour( 14, 112, 219 );
        p.blueFill = wxColour( 14, 112, 219, 46 );

        p.teal     = wxColour( 12, 138, 156 );
        p.tealFill = wxColour( 12, 138, 156, 46 );

        p.green     = wxColour( 26, 146, 76 );
        p.greenFill = wxColour( 26, 146, 76, 48 );

        p.amber     = wxColour( 206, 110, 10 );
        p.amberFill = wxColour( 206, 110, 10, 50 );

        p.indigo     = wxColour( 98, 80, 206 );
        p.indigoFill = wxColour( 98, 80, 206, 46 );

        p.coral     = wxColour( 212, 64, 68 );
        p.coralFill = wxColour( 212, 64, 68, 48 );
    }
    else
    {
        // macOS Sequoia Light Pro Studio — Apple Xcode / Linear refined duotone
        p.ink      = wxColour( 44, 46, 52 );
        p.inkMuted = wxColour( 118, 124, 136 );
        p.inkSoft  = wxColour( 44, 46, 52, 28 );

        p.blue     = wxColour( 10, 122, 255 );
        p.blueFill = wxColour( 10, 122, 255, 44 );

        p.teal     = wxColour( 0, 154, 182 );
        p.tealFill = wxColour( 0, 154, 182, 44 );

        p.green     = wxColour( 30, 168, 86 );
        p.greenFill = wxColour( 30, 168, 86, 46 );

        p.amber     = wxColour( 226, 122, 12 );
        p.amberFill = wxColour( 226, 122, 12, 48 );

        p.indigo     = wxColour( 108, 86, 226 );
        p.indigoFill = wxColour( 108, 86, 226, 44 );

        p.coral     = wxColour( 229, 72, 77 );
        p.coralFill = wxColour( 229, 72, 77, 46 );
    }

    if( aDisabled )
    {
        const wxColour gray = ( aMode == LIXTEEN_THEME_MODE::DARK )
                                      ? wxColour( 116, 120, 128 )
                                      : wxColour( 156, 162, 172 );
        auto mute = [&]( const wxColour& c ) -> wxColour
        {
            const wxColour b = BlendCol( c, gray, 0.72 );
            return WithAlpha( b, static_cast<unsigned char>( std::lround( b.Alpha() * 0.55 ) ) );
        };
        p.ink        = mute( p.ink );
        p.inkMuted   = mute( p.inkMuted );
        p.inkSoft    = mute( p.inkSoft );
        p.blue       = mute( p.blue );
        p.blueFill   = mute( p.blueFill );
        p.teal       = mute( p.teal );
        p.tealFill   = mute( p.tealFill );
        p.green      = mute( p.green );
        p.greenFill  = mute( p.greenFill );
        p.amber      = mute( p.amber );
        p.amberFill  = mute( p.amberFill );
        p.indigo     = mute( p.indigo );
        p.indigoFill = mute( p.indigoFill );
        p.coral      = mute( p.coral );
        p.coralFill  = mute( p.coralFill );
    }

    return p;
}

GlyphKind MapBitmapToGlyph( BITMAPS aBitmap )
{
    switch( aBitmap )
    {
        // Selection / Move / Transform
        case BITMAPS::cursor:
        case BITMAPS::cursor_shape:
        case BITMAPS::cursor_fullscreen:
        case BITMAPS::cursor_fullscreen45:
        case BITMAPS::select_w_layer:
            return GlyphKind::Cursor;
        case BITMAPS::lasso:
            return GlyphKind::Lasso;
        case BITMAPS::move:
            return GlyphKind::Move;
        case BITMAPS::move_exactly:
        case BITMAPS::move_relative:
        case BITMAPS::set_origin:
        case BITMAPS::align_elements_to_grid:
            return GlyphKind::MoveExact;
        case BITMAPS::drag:
        case BITMAPS::drag_segment:
        case BITMAPS::drag_segment_withslope:
            return GlyphKind::Drag;
        case BITMAPS::rotate_cw:
        case BITMAPS::rotate_cw_x:
        case BITMAPS::rotate_cw_y:
        case BITMAPS::rotate_cw_z:
            return GlyphKind::RotateCW;
        case BITMAPS::rotate_ccw:
        case BITMAPS::rotate_ccw_x:
        case BITMAPS::rotate_ccw_y:
        case BITMAPS::rotate_ccw_z:
            return GlyphKind::RotateCCW;
        case BITMAPS::mirror_h:
            return GlyphKind::MirrorH;
        case BITMAPS::mirror_v:
            return GlyphKind::MirrorV;
        case BITMAPS::align_items:
        case BITMAPS::align_items_left:
        case BITMAPS::text_align_left:
            return GlyphKind::AlignLeft;
        case BITMAPS::align_items_right:
        case BITMAPS::text_align_right:
            return GlyphKind::AlignRight;
        case BITMAPS::align_items_top:
        case BITMAPS::text_align_top:
        case BITMAPS::text_valign_top:
            return GlyphKind::AlignTop;
        case BITMAPS::align_items_bottom:
        case BITMAPS::text_align_bottom:
        case BITMAPS::text_valign_bottom:
            return GlyphKind::AlignBottom;
        case BITMAPS::align_items_center:
        case BITMAPS::text_align_center:
            return GlyphKind::AlignCenter;
        case BITMAPS::align_items_middle:
        case BITMAPS::text_align_middle:
        case BITMAPS::text_valign_center:
            return GlyphKind::AlignMiddle;
        case BITMAPS::distribute_horizontal_centers:
        case BITMAPS::distribute_horizontal_gaps:
            return GlyphKind::DistributeH;
        case BITMAPS::distribute_vertical_centers:
        case BITMAPS::distribute_vertical_gaps:
            return GlyphKind::DistributeV;
        case BITMAPS::locked:
        case BITMAPS::net_locked:
        case BITMAPS::track_locked:
            return GlyphKind::Lock;
        case BITMAPS::unlocked:
        case BITMAPS::net_unlocked:
        case BITMAPS::track_unlocked:
            return GlyphKind::Unlock;
        case BITMAPS::lock_unlock:
            return GlyphKind::LockToggle;
        case BITMAPS::group:
            return GlyphKind::Group;
        case BITMAPS::group_ungroup:
        case BITMAPS::group_remove:
            return GlyphKind::Ungroup;
        case BITMAPS::group_enter:
            return GlyphKind::GroupEnter;
        case BITMAPS::group_leave:
            return GlyphKind::GroupLeave;
        case BITMAPS::anchor:
            return GlyphKind::Anchor;

        // PCB Routing / Vias / Zones / 3D
        case BITMAPS::pcbnew:
        case BITMAPS::icon_pcbnew_24:
        case BITMAPS::add_board:
        case BITMAPS::new_board:
        case BITMAPS::show_board_body:
            return GlyphKind::PcbBoard;
        case BITMAPS::add_tracks:
        case BITMAPS::ps_router:
        case BITMAPS::width_track:
        case BITMAPS::width_track_via:
        case BITMAPS::auto_track_width:
        case BITMAPS::showtrack:
        case BITMAPS::track_sketch:
        case BITMAPS::mode_track:
            return GlyphKind::RouteTrack;
        case BITMAPS::ps_diff_pair:
        case BITMAPS::ps_diff_pair_gap:
        case BITMAPS::ps_diff_pair_tune_length:
        case BITMAPS::ps_diff_pair_tune_phase:
        case BITMAPS::ps_diff_pair_via_gap:
            return GlyphKind::DiffPair;
        case BITMAPS::ps_tune_length:
        case BITMAPS::router_len_tuner:
        case BITMAPS::router_len_tuner_setup:
        case BITMAPS::router_len_tuner_amplitude_incr:
        case BITMAPS::router_len_tuner_amplitude_decr:
        case BITMAPS::router_len_tuner_dist_incr:
        case BITMAPS::router_len_tuner_dist_decr:
            return GlyphKind::TuneLength;
        case BITMAPS::add_via:
        case BITMAPS::via:
        case BITMAPS::via_buried:
        case BITMAPS::via_microvia:
        case BITMAPS::via_sketch:
            return GlyphKind::AddVia;
        case BITMAPS::add_zone:
        case BITMAPS::show_zone:
        case BITMAPS::zone_duplicate:
        case BITMAPS::show_zone_triangulation:
            return GlyphKind::AddZone;
        case BITMAPS::fill_zone:
            return GlyphKind::FillZone;
        case BITMAPS::zone_unfill:
        case BITMAPS::show_zone_disable:
            return GlyphKind::ClearZone;
        case BITMAPS::show_zone_outline_only:
            return GlyphKind::ShowZoneOutline;
        case BITMAPS::add_keepout_area:
        case BITMAPS::add_zone_cutout:
            return GlyphKind::KeepoutZone;
        case BITMAPS::flip_board:
            return GlyphKind::FlipBoard;
        case BITMAPS::three_d:
        case BITMAPS::shape_3d:
        case BITMAPS::shape_3d_back:
        case BITMAPS::options_3drender:
            return GlyphKind::View3D;
        case BITMAPS::export3d:
        case BITMAPS::export_step:
        case BITMAPS::export_gltf:
        case BITMAPS::export_idf:
            return GlyphKind::Export3D;
        case BITMAPS::swap_layer:
        case BITMAPS::select_layer_pair:
            return GlyphKind::SwapLayer;
        case BITMAPS::module:
        case BITMAPS::show_footprint:
        case BITMAPS::new_footprint:
        case BITMAPS::edit_comp_footprint:
        case BITMAPS::load_module_board:
        case BITMAPS::insert_module_board:
        case BITMAPS::pack_footprints:
        case BITMAPS::show_smt:
        case BITMAPS::show_tht:
        case BITMAPS::show_mod_edge:
        case BITMAPS::show_not_in_posfile:
        case BITMAPS::mode_module:
            return GlyphKind::Footprint;
        case BITMAPS::module_editor:
        case BITMAPS::module_wizard:
        case BITMAPS::module_options:
            return GlyphKind::FootprintEditor;
        case BITMAPS::pad:
        case BITMAPS::pad_sketch:
        case BITMAPS::pad_number:
        case BITMAPS::pad_enumerate:
        case BITMAPS::options_pad:
        case BITMAPS::copy_pad_settings:
        case BITMAPS::apply_pad_settings:
        case BITMAPS::push_pad_settings:
        case BITMAPS::custom_pad_to_primitives:
            return GlyphKind::Pad;
        case BITMAPS::pads_remove:
        case BITMAPS::pads_remove_unused:
        case BITMAPS::pads_remove_unused_keep_bottom:
            return GlyphKind::PadRemove;
        case BITMAPS::pads_npth:
        case BITMAPS::pads_npth_bottom:
        case BITMAPS::pads_npth_top:
        case BITMAPS::pads_npth_top_bottom:
        case BITMAPS::pads_reset_unused:
            return GlyphKind::Pad;
        case BITMAPS::cleanup_tracks_and_vias:
        case BITMAPS::cleanup_graphics:
        case BITMAPS::heal_shapes:
            return GlyphKind::CleanupTracks;
        case BITMAPS::general_ratsnest:
        case BITMAPS::show_ratsnest:
        case BITMAPS::tool_ratsnest:
        case BITMAPS::curved_ratsnest:
            return GlyphKind::Ratsnest;
        case BITMAPS::hide_ratsnest:
            return GlyphKind::HideRatsnest;
        case BITMAPS::contrast_mode:
        case BITMAPS::gerbview_show_negative_objects:
            return GlyphKind::ContrastMode;
        case BITMAPS::layers_manager:
        case BITMAPS::show_all_layers:
        case BITMAPS::show_all_copper_layers:
            return GlyphKind::LayersStack;
        case BITMAPS::measurement:
            return GlyphKind::MeasureRuler;
        case BITMAPS::teardrop_sizes:
        case BITMAPS::teardrop_rect_sizes:
        case BITMAPS::teardrop_track_sizes:
            return GlyphKind::Teardrop;
        case BITMAPS::array:
            return GlyphKind::ArrayPattern;

        // Schematic Symbols / Wires / Labels / Hierarchy
        case BITMAPS::eeschema:
        case BITMAPS::icon_eeschema_24:
            return GlyphKind::Schematic;
        case BITMAPS::add_component:
        case BITMAPS::add_symbol_to_schematic:
        case BITMAPS::new_component:
        case BITMAPS::component_select_unit:
        case BITMAPS::icon_cvpcb_24:
        case BITMAPS::edit_cmp_symb_links:
            return GlyphKind::AddComponent;
        case BITMAPS::add_power:
            return GlyphKind::AddPower;
        case BITMAPS::add_line:
        case BITMAPS::lines90:
        case BITMAPS::lines_any:
        case BITMAPS::hv45mode:
        case BITMAPS::ortho:
            return GlyphKind::DrawWire;
        case BITMAPS::add_bus:
        case BITMAPS::add_bus2bus:
        case BITMAPS::bus_definition_tool:
            return GlyphKind::DrawBus;
        case BITMAPS::add_line2bus:
        case BITMAPS::change_entry_orient:
            return GlyphKind::BusEntry;
        case BITMAPS::add_label:
        case BITMAPS::add_line_label:
        case BITMAPS::add_class_flag:
            return GlyphKind::NetLabel;
        case BITMAPS::add_glabel:
            return GlyphKind::GlobalLabel;
        case BITMAPS::add_hierarchical_label:
        case BITMAPS::import_hierarchical_label:
        case BITMAPS::add_hierar_pin:
            return GlyphKind::HierLabel;
        case BITMAPS::add_junction:
        case BITMAPS::add_point:
        case BITMAPS::add_corner:
            return GlyphKind::Junction;
        case BITMAPS::noconn:
        case BITMAPS::show_dnp:
            return GlyphKind::NoConnect;
        case BITMAPS::add_hierarchical_subsheet:
        case BITMAPS::hierarchy_nav:
            return GlyphKind::SubSheet;
        case BITMAPS::enter_sheet:
            return GlyphKind::EnterSheet;
        case BITMAPS::leave_sheet:
            return GlyphKind::LeaveSheet;
        case BITMAPS::pin:
        case BITMAPS::pin2pin:
        case BITMAPS::pin_show_etype:
        case BITMAPS::pin_size_to:
            return GlyphKind::Pin;
        case BITMAPS::hidden_pin:
            return GlyphKind::HiddenPin;
        case BITMAPS::pin_table:
            return GlyphKind::PinTable;
        case BITMAPS::annotate:
        case BITMAPS::annotate_increment:
        case BITMAPS::reannotate_down_left:
        case BITMAPS::reannotate_down_right:
        case BITMAPS::reannotate_left_down:
        case BITMAPS::reannotate_left_up:
        case BITMAPS::reannotate_right_down:
        case BITMAPS::reannotate_right_up:
        case BITMAPS::reannotate_up_left:
        case BITMAPS::reannotate_up_right:
        case BITMAPS::edit_comp_ref:
        case BITMAPS::edit_comp_value:
        case BITMAPS::autoplace_fields:
            return GlyphKind::Annotate;
        case BITMAPS::net_highlight:
        case BITMAPS::net_highlight_schematic:
            return GlyphKind::NetHighlight;
        case BITMAPS::select_same_sheet:
            return GlyphKind::CrossProbe;
        case BITMAPS::break_line:
            return GlyphKind::BreakWire;
        case BITMAPS::slice_line:
            return GlyphKind::SliceWire;
        case BITMAPS::simulator:
        case BITMAPS::sim_add_plot:
        case BITMAPS::sim_add_signal:
        case BITMAPS::sim_command:
        case BITMAPS::sim_tune:
            return GlyphKind::Simulator;
        case BITMAPS::sim_run:
            return GlyphKind::SimRun;
        case BITMAPS::sim_stop:
            return GlyphKind::SimStop;
        case BITMAPS::sim_probe:
            return GlyphKind::SimProbe;
        case BITMAPS::morgan1:
        case BITMAPS::morgan2:
        case BITMAPS::body_style:
            return GlyphKind::BodyStyle;

        // Graphic & Dimension Drawing
        case BITMAPS::add_graphical_segments:
        case BITMAPS::mw_add_line:
        case BITMAPS::mw_add_stub:
            return GlyphKind::DrawLine;
        case BITMAPS::add_graphical_polygon:
        case BITMAPS::merge_polygons:
        case BITMAPS::subtract_polygons:
        case BITMAPS::intersect_polygons:
        case BITMAPS::outset_from_selection:
        case BITMAPS::mw_add_shape:
            return GlyphKind::DrawPoly;
        case BITMAPS::add_rectangle:
        case BITMAPS::mw_add_gap:
            return GlyphKind::DrawRect;
        case BITMAPS::add_circle:
            return GlyphKind::DrawCircle;
        case BITMAPS::add_arc:
        case BITMAPS::mw_add_stub_arc:
            return GlyphKind::DrawArc;
        case BITMAPS::add_bezier:
            return GlyphKind::DrawBezier;
        case BITMAPS::add_aligned_dimension:
        case BITMAPS::add_orthogonal_dimension:
        case BITMAPS::add_radial_dimension:
        case BITMAPS::add_center_dimension:
        case BITMAPS::add_leader:
            return GlyphKind::DrawDim;
        case BITMAPS::text:
        case BITMAPS::text_sketch:
        case BITMAPS::text_bold:
        case BITMAPS::text_italic:
        case BITMAPS::text_mirrored:
            return GlyphKind::DrawText;
        case BITMAPS::add_textbox:
        case BITMAPS::add_barcode:
            return GlyphKind::DrawTextBox;
        case BITMAPS::image:
            return GlyphKind::DrawImage;
        case BITMAPS::chamfer:
        case BITMAPS::fillet:
        case BITMAPS::switch_corner_rounding_shape:
            return GlyphKind::ChamferFillet;
        case BITMAPS::table:
        case BITMAPS::table_select:
        case BITMAPS::table_select_row:
        case BITMAPS::table_select_column:
        case BITMAPS::table_add_row_above:
        case BITMAPS::table_add_row_below:
        case BITMAPS::table_add_column_before:
        case BITMAPS::table_add_column_after:
        case BITMAPS::table_delete_row:
        case BITMAPS::table_delete_column:
        case BITMAPS::table_edit:
            return GlyphKind::Table;

        // File / Import / Export / Libraries
        case BITMAPS::small_plus:
            return GlyphKind::PlusSign;
        case BITMAPS::new_project:
        case BITMAPS::new_project_from_template:
        case BITMAPS::new_generic:
        case BITMAPS::new_document:
        case BITMAPS::small_new_window:
            return GlyphKind::NewFile;
        case BITMAPS::open_project:
        case BITMAPS::directory:
        case BITMAPS::directory_open:
        case BITMAPS::directory_browser:
        case BITMAPS::small_folder:
            return GlyphKind::OpenFolder;
        case BITMAPS::recent:
            return GlyphKind::RecentClock;
        case BITMAPS::save:
            return GlyphKind::Save;
        case BITMAPS::save_as:
            return GlyphKind::SaveAs;
        case BITMAPS::save_all:
            return GlyphKind::SaveAll;
        case BITMAPS::import_module:
        case BITMAPS::import_vector:
        case BITMAPS::import_brd_file:
            return GlyphKind::ImportDxf;
        case BITMAPS::import_project:
        case BITMAPS::import:
        case BITMAPS::import_part:
        case BITMAPS::import_document:
        case BITMAPS::import_footprint_names:
        case BITMAPS::import3d:
        case BITMAPS::restore_from_file:
            return GlyphKind::ImportProject;
        case BITMAPS::export_file:
        case BITMAPS::export_png:
        case BITMAPS::export_svg:
        case BITMAPS::export_module:
        case BITMAPS::export_part:
        case BITMAPS::export_cmp:
        case BITMAPS::export_dsn:
        case BITMAPS::export_footprint_names:
            return GlyphKind::ExportFile;
        case BITMAPS::file_pdf:
        case BITMAPS::plot:
            return GlyphKind::ExportPdf;
        case BITMAPS::file_bom:
        case BITMAPS::post_bom:
        case BITMAPS::spreadsheet:
        case BITMAPS::post_xml:
        case BITMAPS::post_rpt:
            return GlyphKind::ExportBom;
        case BITMAPS::fabrication:
        case BITMAPS::gerber_file:
        case BITMAPS::post_gerber:
        case BITMAPS::post_drill:
        case BITMAPS::post_odb:
        case BITMAPS::post_d356:
        case BITMAPS::post_compo:
        case BITMAPS::post_gencad:
            return GlyphKind::ExportGerber;
        case BITMAPS::netlist:
            return GlyphKind::ExportNetlist;
        case BITMAPS::print_button:
            return GlyphKind::PrintDoc;
        case BITMAPS::sheetset:
            return GlyphKind::SheetSetup;
        case BITMAPS::datasheet:
        case BITMAPS::part_properties:
            return GlyphKind::Datasheet;
        case BITMAPS::library:
        case BITMAPS::libedit:
        case BITMAPS::library_browser:
        case BITMAPS::library_archive:
        case BITMAPS::library_archive_as:
        case BITMAPS::new_library:
        case BITMAPS::add_library:
        case BITMAPS::small_library:
            return GlyphKind::Library;
        case BITMAPS::library_table:
            return GlyphKind::LibraryTable;
        case BITMAPS::export_to_pcbnew:
        case BITMAPS::update_pcb_from_sch:
            return GlyphKind::UpdateToPcb;
        case BITMAPS::update_sch_from_pcb:
            return GlyphKind::UpdateToSch;
        case BITMAPS::exit:
        case BITMAPS::project_close:
            return GlyphKind::ExitClose;

        // Edit / Clipboard / Search / Zoom / Grid
        case BITMAPS::undo:
        case BITMAPS::undelete:
            return GlyphKind::Undo;
        case BITMAPS::redo:
            return GlyphKind::Redo;
        case BITMAPS::cut:
            return GlyphKind::Cut;
        case BITMAPS::copy:
            return GlyphKind::Copy;
        case BITMAPS::paste:
            return GlyphKind::Paste;
        case BITMAPS::paste_special:
            return GlyphKind::PasteSpecial;
        case BITMAPS::duplicate:
            return GlyphKind::Duplicate;
        case BITMAPS::trash:
        case BITMAPS::delete_cursor:
        case BITMAPS::general_deletions:
        case BITMAPS::small_trash:
            return GlyphKind::DeleteTrash;
        case BITMAPS::edit:
        case BITMAPS::editor:
        case BITMAPS::small_edit:
            return GlyphKind::EditPen;
        case BITMAPS::swap:
        case BITMAPS::exchange:
        case BITMAPS::convert:
            return GlyphKind::Swap;
        case BITMAPS::find:
        case BITMAPS::search_tree:
            return GlyphKind::FindSearch;
        case BITMAPS::find_replace:
            return GlyphKind::FindReplace;
        case BITMAPS::zoom:
        case BITMAPS::zoom_area:
        case BITMAPS::zoom_center_on_screen:
            return GlyphKind::ZoomGeneric;
        case BITMAPS::zoom_selection:
            return GlyphKind::ZoomSelection;
        case BITMAPS::zoom_in:
        case BITMAPS::zoom_in_horizontally:
        case BITMAPS::zoom_in_vertically:
            return GlyphKind::ZoomIn;
        case BITMAPS::zoom_out:
        case BITMAPS::zoom_out_horizontally:
        case BITMAPS::zoom_out_vertically:
            return GlyphKind::ZoomOut;
        case BITMAPS::zoom_fit_in_page:
        case BITMAPS::zoom_fit_to_objects:
        case BITMAPS::zoom_auto_fit_in_page:
        case BITMAPS::zoom_page:
            return GlyphKind::ZoomFit;
        case BITMAPS::grid:
        case BITMAPS::grid_select:
        case BITMAPS::grid_select_axis:
        case BITMAPS::grid_override:
            return GlyphKind::GridMatrix;
        case BITMAPS::filter:
            return GlyphKind::FilterFunnel;

        // Verification / Settings / Tools / Misc
        case BITMAPS::erc:
        case BITMAPS::erc_green:
            return GlyphKind::CheckErc;
        case BITMAPS::drc:
        case BITMAPS::drc_off:
            return GlyphKind::CheckDrc;
        case BITMAPS::checked_ok:
            return GlyphKind::CheckOk;
        case BITMAPS::cancel:
        case BITMAPS::marker_exclude:
            return GlyphKind::CancelX;
        case BITMAPS::preference:
        case BITMAPS::config:
        case BITMAPS::options_generic:
        case BITMAPS::options_generic_16:
        case BITMAPS::options_board:
        case BITMAPS::options_schematic:
            return GlyphKind::SettingsGear;
        case BITMAPS::tools:
        case BITMAPS::special_tools:
        case BITMAPS::show_other:
        case BITMAPS::puzzle_piece:
        case BITMAPS::py_script:
        case BITMAPS::rescue:
        case BITMAPS::path:
        case BITMAPS::icon_pcbcalculator_24:
            return GlyphKind::ToolsSliders;
        case BITMAPS::hotkeys:
            return GlyphKind::HotkeysCmd;
        case BITMAPS::refresh:
        case BITMAPS::reload:
        case BITMAPS::repaint:
        case BITMAPS::small_refresh:
            return GlyphKind::Refresh;
        case BITMAPS::help:
        case BITMAPS::help_online:
        case BITMAPS::question_mark:
            return GlyphKind::HelpQuestion;
        case BITMAPS::info:
        case BITMAPS::about:
        case BITMAPS::bug:
            return GlyphKind::InfoCircle;
        case BITMAPS::unit_mm:
        case BITMAPS::unit_mil:
        case BITMAPS::unit_inch:
        case BITMAPS::polar_coord:
            return GlyphKind::UnitRuler;
        case BITMAPS::ray_tracing:
            return GlyphKind::RayTracing;
        case BITMAPS::axis3d:
        case BITMAPS::axis3d_top:
        case BITMAPS::axis3d_bottom:
        case BITMAPS::axis3d_front:
        case BITMAPS::axis3d_back:
        case BITMAPS::axis3d_left:
        case BITMAPS::axis3d_right:
            return GlyphKind::Axis3D;
        case BITMAPS::up:
        case BITMAPS::small_up:
        case BITMAPS::small_top:
            return GlyphKind::ArrowUp;
        case BITMAPS::down:
        case BITMAPS::small_down:
        case BITMAPS::small_bottom:
        case BITMAPS::small_sort_desc:
            return GlyphKind::ArrowDown;
        case BITMAPS::left:
        case BITMAPS::lib_previous:
        case BITMAPS::marker_previous:
            return GlyphKind::ArrowLeft;
        case BITMAPS::right:
        case BITMAPS::lib_next:
        case BITMAPS::marker_next:
            return GlyphKind::ArrowRight;

        // Git Status Badges
        case BITMAPS::git_good_check:
            return GlyphKind::GitClean;
        case BITMAPS::git_modified:
            return GlyphKind::GitModified;
        case BITMAPS::git_add:
            return GlyphKind::GitAdded;
        case BITMAPS::git_delete:
            return GlyphKind::GitDeleted;
        case BITMAPS::git_conflict:
        case BITMAPS::small_warning:
        case BITMAPS::dialog_warning:
            return GlyphKind::GitConflict;
        case BITMAPS::git_changed_ahead:
            return GlyphKind::GitAhead;
        case BITMAPS::git_out_of_date:
            return GlyphKind::GitBehind;

        default:
            return GlyphKind::None;
    }
}

void StrokePts( wxGraphicsContext& aGc,
                std::initializer_list<std::pair<double, double>> aPts,
                bool aClosed = false )
{
    if( aPts.size() < 2 )
        return;

    wxGraphicsPath path = aGc.CreatePath();
    bool           first = true;
    for( const auto& pt : aPts )
    {
        if( first )
        {
            path.MoveToPoint( pt.first, pt.second );
            first = false;
        }
        else
        {
            path.AddLineToPoint( pt.first, pt.second );
        }
    }
    if( aClosed )
        path.CloseSubpath();
    aGc.StrokePath( path );
}

void FillPts( wxGraphicsContext& aGc,
              std::initializer_list<std::pair<double, double>> aPts,
              const wxColour& aFillCol )
{
    if( aPts.size() < 3 )
        return;

    wxGraphicsPath path = aGc.CreatePath();
    bool           first = true;
    for( const auto& pt : aPts )
    {
        if( first )
        {
            path.MoveToPoint( pt.first, pt.second );
            first = false;
        }
        else
        {
            path.AddLineToPoint( pt.first, pt.second );
        }
    }
    path.CloseSubpath();
    aGc.SetPen( *wxTRANSPARENT_PEN );
    aGc.SetBrush( aGc.CreateBrush( wxBrush( aFillCol ) ) );
    aGc.FillPath( path );
}

void DrawSparkle4( wxGraphicsContext& aGc, double aCx, double aCy, double aR, const wxColour& aCol )
{
    const double mid = aR * 0.24;
    wxGraphicsPath star = aGc.CreatePath();
    star.MoveToPoint( aCx, aCy - aR );
    star.AddQuadCurveToPoint( aCx + mid, aCy - mid, aCx + aR, aCy );
    star.AddQuadCurveToPoint( aCx + mid, aCy + mid, aCx, aCy + aR );
    star.AddQuadCurveToPoint( aCx - mid, aCy + mid, aCx - aR, aCy );
    star.AddQuadCurveToPoint( aCx - mid, aCy - mid, aCx, aCy - aR );
    star.CloseSubpath();
    aGc.SetPen( *wxTRANSPARENT_PEN );
    aGc.SetBrush( aGc.CreateBrush( wxBrush( aCol ) ) );
    aGc.FillPath( star );
}

void RenderGlyphOn24Grid( wxGraphicsContext& aGc, GlyphKind aKind, const DuotonePalette& aPal )
{
    static constexpr double kW    = 1.85;
    static constexpr double kThin = 1.40;
    static constexpr double kBold = 2.15;

    auto mkPen = [&]( const wxColour& aCol, double aW = 1.85, wxPenStyle aStyle = wxPENSTYLE_SOLID )
    {
        return aGc.CreatePen(
                wxGraphicsPenInfo( aCol, aW ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ).Style( aStyle ) );
    };

    const wxGraphicsPen inkPen      = mkPen( aPal.ink, kW );
    const wxGraphicsPen inkThin     = mkPen( aPal.ink, kThin );
    const wxGraphicsPen mutedThin   = mkPen( aPal.inkMuted, kThin );
    const wxGraphicsPen bluePen     = mkPen( aPal.blue, kW );
    const wxGraphicsPen blueBold    = mkPen( aPal.blue, kBold );
    const wxGraphicsPen tealPen     = mkPen( aPal.teal, kW );
    const wxGraphicsPen greenPen    = mkPen( aPal.green, kW );
    const wxGraphicsPen amberPen    = mkPen( aPal.amber, kW );
    const wxGraphicsPen indigoPen   = mkPen( aPal.indigo, kW );
    const wxGraphicsPen coralPen    = mkPen( aPal.coral, kW );

    auto dot = [&]( double cx, double cy, double r, const wxColour& col )
    {
        aGc.SetPen( *wxTRANSPARENT_PEN );
        aGc.SetBrush( aGc.CreateBrush( wxBrush( col ) ) );
        aGc.DrawEllipse( cx - r, cy - r, r * 2.0, r * 2.0 );
    };

    auto ringPad = [&]( double cx, double cy, double r, const wxColour& strokeCol, const wxColour& fillCol )
    {
        aGc.SetBrush( aGc.CreateBrush( wxBrush( fillCol ) ) );
        aGc.SetPen( mkPen( strokeCol, 1.75 ) );
        aGc.DrawEllipse( cx - r, cy - r, r * 2.0, r * 2.0 );
    };

    auto roundedBox = [&]( double x, double y, double w, double h, double r,
                           const wxColour& strokeCol, const wxColour& fillCol, double sw = 1.85 )
    {
        if( fillCol.Alpha() > 0 )
            aGc.SetBrush( aGc.CreateBrush( wxBrush( fillCol ) ) );
        else
            aGc.SetBrush( *wxTRANSPARENT_BRUSH );

        if( strokeCol.Alpha() > 0 )
            aGc.SetPen( mkPen( strokeCol, sw ) );
        else
            aGc.SetPen( *wxTRANSPARENT_PEN );

        aGc.DrawRoundedRectangle( x, y, w, h, r );
    };

    switch( aKind )
    {
        // ===================== SELECTION / MOVE / TRANSFORM =====================
        case GlyphKind::Cursor:
            FillPts( aGc, { { 6.2, 3.8 }, { 6.2, 18.0 }, { 10.2, 14.2 }, { 13.6, 20.2 }, { 15.8, 19.0 }, { 12.4, 13.2 }, { 17.8, 13.2 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 6.2, 3.8 }, { 6.2, 18.0 }, { 10.2, 14.2 }, { 13.6, 20.2 }, { 15.8, 19.0 }, { 12.4, 13.2 }, { 17.8, 13.2 } }, true );
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 6.2, 3.8 }, { 17.8, 13.2 } } );
            break;

        case GlyphKind::Lasso:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( mkPen( aPal.blue, kW, wxPENSTYLE_SHORT_DASH ) );
            aGc.DrawEllipse( 4.0, 4.5, 16.0, 12.0 );
            aGc.SetPen( inkPen );
            aGc.SetBrush( *wxTRANSPARENT_BRUSH );
            aGc.DrawEllipse( 13.5, 14.5, 4.5, 4.5 );
            aGc.StrokeLine( 17.2, 18.2, 20.2, 20.8 );
            break;

        case GlyphKind::Move:
            // Sleek 4-way precision compass cross: neutral stems + Cobalt Blue tips + luminous center ring
            dot( 12.0, 12.0, 3.6, aPal.blueFill );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 12.0, 4.4, 12.0, 9.6 );
            aGc.StrokeLine( 12.0, 14.4, 12.0, 19.6 );
            aGc.StrokeLine( 4.4, 12.0, 9.6, 12.0 );
            aGc.StrokeLine( 14.4, 12.0, 19.6, 12.0 );
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 9.2, 6.8 }, { 12.0, 3.8 }, { 14.8, 6.8 } } );
            StrokePts( aGc, { { 9.2, 17.2 }, { 12.0, 20.2 }, { 14.8, 17.2 } } );
            StrokePts( aGc, { { 6.8, 9.2 }, { 3.8, 12.0 }, { 6.8, 14.8 } } );
            StrokePts( aGc, { { 17.2, 9.2 }, { 20.2, 12.0 }, { 17.2, 14.8 } } );
            ringPad( 12.0, 12.0, 2.3, aPal.blue, aPal.blueFill );
            break;

        case GlyphKind::MoveExact:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( bluePen );
            aGc.DrawEllipse( 6.0, 6.0, 12.0, 12.0 );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 12.0, 2.8, 12.0, 7.2 );
            aGc.StrokeLine( 12.0, 16.8, 12.0, 21.2 );
            aGc.StrokeLine( 2.8, 12.0, 7.2, 12.0 );
            aGc.StrokeLine( 16.8, 12.0, 21.2, 12.0 );
            dot( 12.0, 12.0, 2.1, aPal.blue );
            break;

        case GlyphKind::Drag:
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.2, 17.5 }, { 10.5, 11.5 }, { 10.5, 5.5 } } );
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 10.5, 11.5 }, { 18.8, 11.5 } } );
            StrokePts( aGc, { { 15.8, 8.5 }, { 19.2, 11.5 }, { 15.8, 14.5 } } );
            ringPad( 10.5, 11.5, 2.4, aPal.blue, aPal.blueFill );
            break;

        case GlyphKind::RotateCW:
        {
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.indigoFill ) ) );
            aGc.SetPen( *wxTRANSPARENT_PEN );
            aGc.DrawEllipse( 5.5, 5.5, 13.0, 13.0 );
            aGc.SetPen( indigoPen );
            wxGraphicsPath arc = aGc.CreatePath();
            arc.AddArc( 12.0, 12.0, 6.6, -kPi * 0.72, kPi * 0.72, true );
            aGc.StrokePath( arc );
            StrokePts( aGc, { { 15.5, 4.4 }, { 18.4, 7.6 }, { 14.4, 8.6 } } );
            dot( 12.0, 12.0, 1.8, aPal.ink );
            break;
        }

        case GlyphKind::RotateCCW:
        {
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.indigoFill ) ) );
            aGc.SetPen( *wxTRANSPARENT_PEN );
            aGc.DrawEllipse( 5.5, 5.5, 13.0, 13.0 );
            aGc.SetPen( indigoPen );
            wxGraphicsPath arc = aGc.CreatePath();
            arc.AddArc( 12.0, 12.0, 6.6, -kPi * 0.28, kPi * 0.28, false );
            aGc.StrokePath( arc );
            StrokePts( aGc, { { 8.5, 4.4 }, { 5.6, 7.6 }, { 9.6, 8.6 } } );
            dot( 12.0, 12.0, 1.8, aPal.ink );
            break;
        }

        case GlyphKind::MirrorH:
            FillPts( aGc, { { 4.0, 17.5 }, { 9.4, 6.5 }, { 9.4, 17.5 } }, aPal.indigoFill );
            aGc.SetPen( indigoPen );
            StrokePts( aGc, { { 4.0, 17.5 }, { 9.4, 6.5 }, { 9.4, 17.5 } }, true );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 20.0, 17.5 }, { 14.6, 6.5 }, { 14.6, 17.5 } }, true );
            aGc.SetPen( mkPen( aPal.indigo, 1.5, wxPENSTYLE_SHORT_DASH ) );
            aGc.StrokeLine( 12.0, 3.8, 12.0, 20.2 );
            break;

        case GlyphKind::MirrorV:
            FillPts( aGc, { { 6.5, 9.4 }, { 17.5, 9.4 }, { 17.5, 4.0 } }, aPal.indigoFill );
            aGc.SetPen( indigoPen );
            StrokePts( aGc, { { 6.5, 9.4 }, { 17.5, 9.4 }, { 17.5, 4.0 } }, true );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 6.5, 14.6 }, { 17.5, 14.6 }, { 17.5, 20.0 } }, true );
            aGc.SetPen( mkPen( aPal.indigo, 1.5, wxPENSTYLE_SHORT_DASH ) );
            aGc.StrokeLine( 3.8, 12.0, 20.2, 12.0 );
            break;

        case GlyphKind::AlignLeft:
            aGc.SetPen( blueBold );
            aGc.StrokeLine( 4.5, 3.8, 4.5, 20.2 );
            roundedBox( 7.8, 6.0, 11.5, 4.5, 1.4, aPal.ink, aPal.blueFill, 1.65 );
            roundedBox( 7.8, 13.5, 7.8, 4.5, 1.4, aPal.ink, aPal.inkSoft, 1.65 );
            break;

        case GlyphKind::AlignRight:
            aGc.SetPen( blueBold );
            aGc.StrokeLine( 19.5, 3.8, 19.5, 20.2 );
            roundedBox( 4.7, 6.0, 11.5, 4.5, 1.4, aPal.ink, aPal.blueFill, 1.65 );
            roundedBox( 8.4, 13.5, 7.8, 4.5, 1.4, aPal.ink, aPal.inkSoft, 1.65 );
            break;

        case GlyphKind::AlignTop:
            aGc.SetPen( blueBold );
            aGc.StrokeLine( 3.8, 4.5, 20.2, 4.5 );
            roundedBox( 6.0, 7.8, 4.5, 11.5, 1.4, aPal.ink, aPal.blueFill, 1.65 );
            roundedBox( 13.5, 7.8, 4.5, 7.8, 1.4, aPal.ink, aPal.inkSoft, 1.65 );
            break;

        case GlyphKind::AlignBottom:
            aGc.SetPen( blueBold );
            aGc.StrokeLine( 3.8, 19.5, 20.2, 19.5 );
            roundedBox( 6.0, 4.7, 4.5, 11.5, 1.4, aPal.ink, aPal.blueFill, 1.65 );
            roundedBox( 13.5, 8.4, 4.5, 7.8, 1.4, aPal.ink, aPal.inkSoft, 1.65 );
            break;

        case GlyphKind::AlignCenter:
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 3.5, 12.0, 20.5 );
            roundedBox( 5.5, 6.2, 13.0, 4.4, 1.4, aPal.ink, aPal.blueFill, 1.65 );
            roundedBox( 7.8, 13.4, 8.4, 4.4, 1.4, aPal.ink, aPal.inkSoft, 1.65 );
            break;

        case GlyphKind::AlignMiddle:
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 3.5, 12.0, 20.5, 12.0 );
            roundedBox( 6.2, 5.5, 4.4, 13.0, 1.4, aPal.ink, aPal.blueFill, 1.65 );
            roundedBox( 13.4, 7.8, 4.4, 8.4, 1.4, aPal.ink, aPal.inkSoft, 1.65 );
            break;

        case GlyphKind::DistributeH:
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 4.2, 4.2, 4.2, 19.8 );
            aGc.StrokeLine( 19.8, 4.2, 19.8, 19.8 );
            roundedBox( 9.5, 6.2, 5.0, 11.6, 1.5, aPal.ink, aPal.blueFill, 1.65 );
            break;

        case GlyphKind::DistributeV:
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 4.2, 4.2, 19.8, 4.2 );
            aGc.StrokeLine( 4.2, 19.8, 19.8, 19.8 );
            roundedBox( 6.2, 9.5, 11.6, 5.0, 1.5, aPal.ink, aPal.blueFill, 1.65 );
            break;

        case GlyphKind::Lock:
            aGc.SetPen( inkPen );
            {
                wxGraphicsPath shackle = aGc.CreatePath();
                shackle.MoveToPoint( 8.2, 10.8 );
                shackle.AddLineToPoint( 8.2, 7.8 );
                shackle.AddArc( 12.0, 7.8, 3.8, kPi, 0.0, true );
                shackle.AddLineToPoint( 15.8, 10.8 );
                aGc.StrokePath( shackle );
            }
            roundedBox( 5.4, 10.6, 13.2, 9.4, 2.4, aPal.amber, aPal.amberFill );
            dot( 12.0, 15.3, 1.5, aPal.amber );
            break;

        case GlyphKind::Unlock:
            aGc.SetPen( inkPen );
            {
                wxGraphicsPath shackle = aGc.CreatePath();
                shackle.MoveToPoint( 8.2, 10.8 );
                shackle.AddLineToPoint( 8.2, 7.4 );
                shackle.AddArc( 12.0, 7.4, 3.8, kPi, -kPi * 0.25, true );
                aGc.StrokePath( shackle );
            }
            roundedBox( 5.4, 10.6, 13.2, 9.4, 2.4, aPal.green, aPal.greenFill );
            dot( 12.0, 15.3, 1.5, aPal.green );
            break;

        case GlyphKind::LockToggle:
            aGc.SetPen( inkPen );
            {
                wxGraphicsPath shackle = aGc.CreatePath();
                shackle.MoveToPoint( 8.2, 10.8 );
                shackle.AddLineToPoint( 8.2, 7.8 );
                shackle.AddArc( 12.0, 7.8, 3.8, kPi, 0.0, true );
                shackle.AddLineToPoint( 15.8, 10.8 );
                aGc.StrokePath( shackle );
            }
            roundedBox( 5.4, 10.6, 13.2, 9.4, 2.4, aPal.ink, aPal.amberFill );
            dot( 12.0, 15.3, 1.5, aPal.amber );
            break;

        case GlyphKind::Group:
            roundedBox( 4.0, 4.0, 16.0, 16.0, 2.6, aPal.blue, aPal.blueFill, 1.55 );
            roundedBox( 7.2, 7.2, 5.2, 5.2, 1.2, aPal.ink, wxColour( 0, 0, 0, 0 ), 1.55 );
            roundedBox( 11.6, 11.6, 5.2, 5.2, 1.2, aPal.ink, wxColour( 0, 0, 0, 0 ), 1.55 );
            break;

        case GlyphKind::Ungroup:
            roundedBox( 4.2, 4.2, 8.2, 8.2, 1.8, aPal.ink, aPal.inkSoft, 1.65 );
            roundedBox( 11.6, 11.6, 8.2, 8.2, 1.8, aPal.coral, aPal.coralFill, 1.65 );
            break;

        case GlyphKind::GroupEnter:
            roundedBox( 4.0, 4.0, 16.0, 16.0, 2.6, aPal.ink, aPal.blueFill, 1.6 );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 7.0, 12.0, 14.8, 12.0 );
            StrokePts( aGc, { { 11.8, 9.0 }, { 15.2, 12.0 }, { 11.8, 15.0 } } );
            break;

        case GlyphKind::GroupLeave:
            roundedBox( 4.0, 4.0, 16.0, 16.0, 2.6, aPal.ink, aPal.indigoFill, 1.6 );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 9.2, 12.0, 17.0, 12.0 );
            StrokePts( aGc, { { 12.2, 9.0 }, { 8.8, 12.0 }, { 12.2, 15.0 } } );
            break;

        case GlyphKind::Anchor:
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 12.0, 6.8, 12.0, 19.5 );
            aGc.StrokeLine( 7.8, 10.6, 16.2, 10.6 );
            {
                wxGraphicsPath hook = aGc.CreatePath();
                hook.AddArc( 12.0, 13.5, 6.2, kPi * 0.15, kPi * 0.85, true );
                aGc.StrokePath( hook );
            }
            ringPad( 12.0, 5.2, 2.0, aPal.ink, aPal.indigoFill );
            break;

        // ===================== PCB ROUTING / VIAS / ZONES / 3D =====================
        case GlyphKind::PcbBoard:
            roundedBox( 3.6, 4.4, 16.8, 15.2, 2.6, aPal.ink, aPal.greenFill );
            aGc.SetPen( greenPen );
            StrokePts( aGc, { { 7.4, 14.8 }, { 10.8, 14.8 }, { 13.4, 9.2 }, { 16.8, 9.2 } } );
            dot( 7.4, 14.8, 1.85, aPal.green );
            dot( 16.8, 9.2, 1.85, aPal.green );
            dot( 7.8, 8.8, 1.5, aPal.amber );
            break;

        case GlyphKind::RouteTrack:
            // Luminous Cobalt Blue 45° copper trace with glowing concentric solder-pad rings
            aGc.SetPen( blueBold );
            StrokePts( aGc, { { 7.0, 17.4 }, { 11.2, 17.4 }, { 15.2, 13.4 }, { 15.2, 8.8 } } );
            ringPad( 5.4, 17.4, 2.6, aPal.ink, aPal.blueFill );
            dot( 5.4, 17.4, 1.1, aPal.blue );
            ringPad( 16.6, 6.6, 2.6, aPal.blue, aPal.blueFill );
            dot( 16.6, 6.6, 1.1, aPal.blue );
            break;

        case GlyphKind::DiffPair:
            // Twin coupled 45° traces: upper Cobalt Blue + lower Ocean Teal + crisp end pads
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 4.2, 14.2 }, { 8.4, 14.2 }, { 14.0, 7.6 }, { 19.6, 7.6 } } );
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 4.2, 18.2 }, { 10.0, 18.2 }, { 15.6, 11.6 }, { 19.6, 11.6 } } );
            ringPad( 4.4, 14.2, 1.8, aPal.blue, aPal.blueFill );
            ringPad( 19.4, 7.6, 1.8, aPal.blue, aPal.blueFill );
            ringPad( 4.4, 18.2, 1.8, aPal.teal, aPal.tealFill );
            ringPad( 19.4, 11.6, 1.8, aPal.teal, aPal.tealFill );
            // Subtle coupling "+" badge
            aGc.SetPen( inkThin );
            aGc.StrokeLine( 6.0, 6.8, 9.6, 6.8 );
            aGc.StrokeLine( 7.8, 5.0, 7.8, 8.6 );
            break;

        case GlyphKind::TuneLength:
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 3.5, 16.0 }, { 7.0, 16.0 }, { 7.0, 8.0 }, { 11.5, 8.0 }, { 11.5, 16.0 }, { 16.0, 16.0 }, { 16.0, 8.0 }, { 20.5, 8.0 } } );
            dot( 3.8, 16.0, 1.6, aPal.blue );
            dot( 20.2, 8.0, 1.6, aPal.blue );
            break;

        case GlyphKind::AddVia:
            // Copper Amber annular via ring + fanned Cobalt Blue traces
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 3.0, 12.0, 6.2, 12.0 );
            aGc.StrokeLine( 17.8, 12.0, 21.0, 12.0 );
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.amberFill ) ) );
            aGc.SetPen( mkPen( aPal.amber, 2.3 ) );
            aGc.DrawEllipse( 6.4, 6.4, 11.2, 11.2 );
            aGc.SetBrush( *wxTRANSPARENT_BRUSH );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 9.8, 9.8, 4.4, 4.4 );
            break;

        case GlyphKind::AddZone:
            // Chamfered copper polygon with warm Copper Amber glow + delicate hatching + Amber vertices
            FillPts( aGc, { { 4.4, 4.8 }, { 15.6, 4.8 }, { 19.6, 8.8 }, { 19.6, 19.2 }, { 4.4, 19.2 } }, aPal.amberFill );
            aGc.SetPen( mkPen( aPal.amber, 1.35 ) );
            aGc.StrokeLine( 7.0, 16.6, 16.6, 7.0 );
            aGc.StrokeLine( 7.0, 11.8, 11.8, 7.0 );
            aGc.StrokeLine( 11.8, 16.6, 16.8, 11.6 );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.4, 4.8 }, { 15.6, 4.8 }, { 19.6, 8.8 }, { 19.6, 19.2 }, { 4.4, 19.2 } }, true );
            dot( 4.4, 4.8, 1.5, aPal.amber );
            dot( 15.6, 4.8, 1.5, aPal.amber );
            dot( 19.6, 8.8, 1.5, aPal.amber );
            dot( 19.6, 19.2, 1.5, aPal.amber );
            dot( 4.4, 19.2, 1.5, aPal.amber );
            break;

        case GlyphKind::FillZone:
            // Sleek copper plate filled with warm Amber glow + diagonal hatch + Emerald check badge (NO paint bucket!)
            FillPts( aGc, { { 4.2, 4.2 }, { 17.8, 4.2 }, { 17.8, 17.8 }, { 4.2, 17.8 } }, aPal.amberFill );
            aGc.SetPen( mkPen( aPal.amber, 1.45 ) );
            aGc.StrokeLine( 6.6, 14.8, 14.8, 6.6 );
            aGc.StrokeLine( 6.6, 10.4, 10.4, 6.6 );
            aGc.StrokeLine( 10.6, 15.2, 15.2, 10.6 );
            roundedBox( 4.2, 4.2, 13.6, 13.6, 2.2, aPal.ink, wxColour( 0, 0, 0, 0 ), 1.7 );
            // Emerald completion check badge
            dot( 16.6, 16.6, 4.4, aPal.green );
            aGc.SetPen( mkPen( wxColour( 255, 255, 255 ), 1.75 ) );
            StrokePts( aGc, { { 14.6, 16.7 }, { 16.1, 18.2 }, { 18.8, 15.0 } } );
            break;

        case GlyphKind::ClearZone:
            // Clean hollow dashed copper plate + Coral Rose clear badge (NO crossed paint bucket!)
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.coralFill ) ) );
            aGc.SetPen( mkPen( aPal.inkMuted, 1.65, wxPENSTYLE_SHORT_DASH ) );
            aGc.DrawRoundedRectangle( 4.2, 4.2, 13.6, 13.6, 2.2 );
            // Coral Rose × clear badge
            dot( 16.6, 16.6, 4.4, aPal.coral );
            aGc.SetPen( mkPen( wxColour( 255, 255, 255 ), 1.75 ) );
            aGc.StrokeLine( 14.8, 14.8, 18.4, 18.4 );
            aGc.StrokeLine( 18.4, 14.8, 14.8, 18.4 );
            break;

        case GlyphKind::ShowZoneOutline:
            roundedBox( 4.4, 4.4, 15.2, 15.2, 2.4, aPal.amber, wxColour( 0, 0, 0, 0 ), 1.85 );
            dot( 4.8, 4.8, 1.4, aPal.ink );
            dot( 19.2, 4.8, 1.4, aPal.ink );
            dot( 19.2, 19.2, 1.4, aPal.ink );
            dot( 4.8, 19.2, 1.4, aPal.ink );
            break;

        case GlyphKind::KeepoutZone:
            roundedBox( 4.2, 4.2, 15.6, 15.6, 2.6, aPal.coral, aPal.coralFill, 1.75 );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 7.2, 16.8, 16.8, 7.2 );
            break;

        case GlyphKind::FlipBoard:
            // Symmetric board halves across a Royal Indigo mirror axis + curved flip arc on top
            roundedBox( 3.6, 7.8, 6.2, 11.4, 1.8, aPal.indigo, aPal.indigoFill, 1.7 );
            roundedBox( 14.2, 7.8, 6.2, 11.4, 1.8, aPal.ink, aPal.inkSoft, 1.7 );
            aGc.SetPen( mkPen( aPal.indigo, 1.5, wxPENSTYLE_SHORT_DASH ) );
            aGc.StrokeLine( 12.0, 5.2, 12.0, 20.6 );
            aGc.SetPen( indigoPen );
            {
                wxGraphicsPath flipArc = aGc.CreatePath();
                flipArc.MoveToPoint( 7.6, 5.2 );
                flipArc.AddQuadCurveToPoint( 12.0, 2.4, 16.4, 5.2 );
                aGc.StrokePath( flipArc );
            }
            StrokePts( aGc, { { 14.5, 3.6 }, { 16.8, 5.4 }, { 14.2, 6.4 } } );
            break;

        case GlyphKind::View3D:
            // Sleek isometric shaded 3D cube: luminous Emerald Mint top face, subtle left shade, crisp edges
            FillPts( aGc, { { 12.0, 3.4 }, { 19.8, 7.8 }, { 12.0, 12.2 }, { 4.2, 7.8 } }, aPal.greenFill );
            FillPts( aGc, { { 4.2, 7.8 }, { 12.0, 12.2 }, { 12.0, 20.6 }, { 4.2, 16.2 } }, aPal.inkSoft );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 12.0, 3.4 }, { 19.8, 7.8 }, { 19.8, 16.2 }, { 12.0, 20.6 }, { 4.2, 16.2 }, { 4.2, 7.8 } }, true );
            aGc.SetPen( greenPen );
            StrokePts( aGc, { { 4.2, 7.8 }, { 12.0, 12.2 }, { 19.8, 7.8 } } );
            aGc.StrokeLine( 12.0, 12.2, 12.0, 20.6 );
            break;

        case GlyphKind::Export3D:
            FillPts( aGc, { { 10.6, 4.4 }, { 17.2, 8.0 }, { 10.6, 11.6 }, { 4.0, 8.0 } }, aPal.greenFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 10.6, 4.4 }, { 17.2, 8.0 }, { 17.2, 15.2 }, { 10.6, 18.8 }, { 4.0, 15.2 }, { 4.0, 8.0 } }, true );
            aGc.SetPen( greenPen );
            StrokePts( aGc, { { 4.0, 8.0 }, { 10.6, 11.6 }, { 17.2, 8.0 } } );
            aGc.StrokeLine( 10.6, 11.6, 10.6, 18.8 );
            // Crisp upward-right export arrow
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 14.8, 20.0, 20.2, 14.6 );
            StrokePts( aGc, { { 16.4, 14.6 }, { 20.2, 14.6 }, { 20.2, 18.4 } } );
            break;

        case GlyphKind::SwapLayer:
            FillPts( aGc, { { 12.0, 4.0 }, { 19.6, 8.0 }, { 12.0, 12.0 }, { 4.4, 8.0 } }, aPal.tealFill );
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 12.0, 4.0 }, { 19.6, 8.0 }, { 12.0, 12.0 }, { 4.4, 8.0 } }, true );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.4, 15.2 }, { 12.0, 19.2 }, { 19.6, 15.2 } } );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 11.8, 12.0, 16.0 );
            break;

        case GlyphKind::Footprint:
            // Sleek SMD IC footprint: soft Royal Indigo body + warm Copper Amber perimeter pads
            roundedBox( 6.8, 6.8, 10.4, 10.4, 2.0, aPal.ink, aPal.indigoFill, 1.7 );
            aGc.SetPen( amberPen );
            for( double pos : { 9.2, 12.0, 14.8 } )
            {
                aGc.StrokeLine( 3.6, pos, 6.2, pos );
                aGc.StrokeLine( 17.8, pos, 20.4, pos );
                aGc.StrokeLine( pos, 3.6, pos, 6.2 );
                aGc.StrokeLine( pos, 17.8, pos, 20.4 );
            }
            dot( 9.6, 9.6, 1.2, aPal.indigo );
            break;

        case GlyphKind::FootprintEditor:
            roundedBox( 5.0, 6.0, 11.0, 11.0, 2.0, aPal.ink, aPal.indigoFill, 1.7 );
            aGc.SetPen( amberPen );
            aGc.StrokeLine( 2.8, 9.5, 4.8, 9.5 );
            aGc.StrokeLine( 2.8, 13.5, 4.8, 13.5 );
            // Mini pencil overlay
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 14.2, 19.6, 20.2, 13.6 );
            dot( 13.8, 20.0, 1.1, aPal.blue );
            break;

        case GlyphKind::Pad:
            roundedBox( 4.4, 6.6, 15.2, 10.8, 5.4, aPal.amber, aPal.amberFill, 2.0 );
            aGc.SetBrush( *wxTRANSPARENT_BRUSH );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 9.4, 9.4, 5.2, 5.2 );
            break;

        case GlyphKind::PadRemove:
            roundedBox( 4.4, 6.6, 15.2, 10.8, 5.4, aPal.inkMuted, aPal.coralFill, 1.8 );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 6.0, 18.0, 18.0, 6.0 );
            break;

        case GlyphKind::CleanupTracks:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 5.0, 19.0, 14.6, 9.4 );
            DrawSparkle4( aGc, 16.8, 7.2, 4.0, aPal.teal );
            DrawSparkle4( aGc, 18.6, 14.8, 2.2, aPal.blue );
            break;

        case GlyphKind::Ratsnest:
            aGc.SetPen( mkPen( aPal.blue, 1.4 ) );
            aGc.StrokeLine( 6.6, 7.2, 17.4, 7.6 );
            aGc.StrokeLine( 6.2, 8.2, 11.8, 17.2 );
            aGc.StrokeLine( 17.6, 8.6, 12.6, 17.2 );
            ringPad( 6.2, 7.2, 2.1, aPal.ink, aPal.blueFill );
            ringPad( 17.8, 7.8, 2.1, aPal.ink, aPal.tealFill );
            ringPad( 12.2, 17.6, 2.1, aPal.blue, aPal.blueFill );
            break;

        case GlyphKind::HideRatsnest:
            aGc.SetPen( mutedThin );
            aGc.StrokeLine( 6.6, 7.2, 17.4, 7.6 );
            aGc.StrokeLine( 6.2, 8.2, 11.8, 17.2 );
            dot( 6.2, 7.2, 1.8, aPal.inkMuted );
            dot( 17.8, 7.8, 1.8, aPal.inkMuted );
            dot( 12.2, 17.6, 1.8, aPal.inkMuted );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 4.6, 19.4, 19.4, 4.6 );
            break;

        case GlyphKind::ContrastMode:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.indigoFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 4.2, 4.2, 15.6, 15.6 );
            {
                wxGraphicsPath half = aGc.CreatePath();
                half.MoveToPoint( 12.0, 4.2 );
                half.AddArc( 12.0, 12.0, 7.8, -kPi * 0.5, kPi * 0.5, true );
                half.CloseSubpath();
                aGc.SetPen( *wxTRANSPARENT_PEN );
                aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.indigo ) ) );
                aGc.FillPath( half );
            }
            break;

        case GlyphKind::LayersStack:
            FillPts( aGc, { { 12.0, 3.8 }, { 19.8, 7.8 }, { 12.0, 11.8 }, { 4.2, 7.8 } }, aPal.blueFill );
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 12.0, 3.8 }, { 19.8, 7.8 }, { 12.0, 11.8 }, { 4.2, 7.8 } }, true );
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 4.2, 12.2 }, { 12.0, 16.2 }, { 19.8, 12.2 } } );
            aGc.SetPen( amberPen );
            StrokePts( aGc, { { 4.2, 16.4 }, { 12.0, 20.4 }, { 19.8, 16.4 } } );
            break;

        case GlyphKind::MeasureRuler:
            roundedBox( 3.6, 7.2, 16.8, 9.6, 2.0, aPal.ink, aPal.indigoFill, 1.75 );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 7.2, 7.4, 7.2, 11.4 );
            aGc.StrokeLine( 10.4, 7.4, 10.4, 13.0 );
            aGc.StrokeLine( 13.6, 7.4, 13.6, 11.4 );
            aGc.StrokeLine( 16.8, 7.4, 16.8, 13.0 );
            break;

        case GlyphKind::Teardrop:
            aGc.SetPen( amberPen );
            aGc.StrokeLine( 3.2, 12.0, 13.0, 12.0 );
            FillPts( aGc, { { 8.0, 12.0 }, { 15.2, 7.2 }, { 15.2, 16.8 } }, aPal.amberFill );
            ringPad( 16.0, 12.0, 4.4, aPal.amber, aPal.amberFill );
            dot( 16.0, 12.0, 1.7, aPal.ink );
            break;

        case GlyphKind::ArrayPattern:
            roundedBox( 4.2, 4.2, 6.2, 6.2, 1.5, aPal.blue, aPal.blueFill, 1.65 );
            roundedBox( 13.6, 4.2, 6.2, 6.2, 1.5, aPal.ink, aPal.inkSoft, 1.65 );
            roundedBox( 4.2, 13.6, 6.2, 6.2, 1.5, aPal.ink, aPal.inkSoft, 1.65 );
            roundedBox( 13.6, 13.6, 6.2, 6.2, 1.5, aPal.blue, aPal.blueFill, 1.65 );
            break;

        // ===================== SCHEMATIC SYMBOLS / WIRES / LABELS =====================
        case GlyphKind::Schematic:
            // Sleek op-amp / logic block with Cobalt Blue glass interior + clean pins
            FillPts( aGc, { { 7.0, 4.8 }, { 17.6, 12.0 }, { 7.0, 19.2 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 7.0, 4.8 }, { 17.6, 12.0 }, { 7.0, 19.2 } }, true );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 3.0, 8.8, 6.8, 8.8 );
            aGc.StrokeLine( 3.0, 15.2, 6.8, 15.2 );
            aGc.StrokeLine( 17.8, 12.0, 21.0, 12.0 );
            break;

        case GlyphKind::AddComponent:
            // Crisp IC/Op-amp symbol with soft Cobalt Blue body + glowing terminal pins
            roundedBox( 6.6, 6.2, 10.8, 11.6, 2.2, aPal.ink, aPal.blueFill, 1.75 );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 3.0, 9.4, 6.4, 9.4 );
            aGc.StrokeLine( 3.0, 14.6, 6.4, 14.6 );
            aGc.StrokeLine( 17.6, 9.4, 21.0, 9.4 );
            aGc.StrokeLine( 17.6, 14.6, 21.0, 14.6 );
            aGc.StrokeLine( 12.0, 9.5, 12.0, 14.5 );
            aGc.StrokeLine( 9.5, 12.0, 14.5, 12.0 );
            break;

        case GlyphKind::AddPower:
            // Copper Amber power supply rail + glowing halo node
            dot( 12.0, 6.0, 3.6, aPal.amberFill );
            aGc.SetPen( amberPen );
            aGc.StrokeLine( 5.8, 7.6, 18.2, 7.6 );
            aGc.StrokeLine( 12.0, 7.6, 12.0, 18.6 );
            dot( 12.0, 5.2, 1.7, aPal.amber );
            ringPad( 12.0, 19.0, 1.8, aPal.ink, aPal.amberFill );
            break;

        case GlyphKind::DrawWire:
            // Crisp orthogonal Emerald Mint schematic wire with bright terminal nodes
            aGc.SetPen( greenPen );
            StrokePts( aGc, { { 5.4, 18.0 }, { 12.0, 18.0 }, { 12.0, 6.0 }, { 18.6, 6.0 } } );
            ringPad( 5.0, 18.0, 2.3, aPal.ink, aPal.greenFill );
            dot( 5.0, 18.0, 1.0, aPal.green );
            ringPad( 19.0, 6.0, 2.3, aPal.green, aPal.greenFill );
            dot( 19.0, 6.0, 1.0, aPal.green );
            break;

        case GlyphKind::DrawBus:
            // Bold Royal Indigo double bus line with branch tap
            aGc.SetPen( mkPen( aPal.indigo, 2.2 ) );
            aGc.StrokeLine( 4.6, 19.4, 19.4, 4.6 );
            aGc.SetPen( mkPen( aPal.indigo, 1.35 ) );
            aGc.StrokeLine( 7.6, 20.2, 20.2, 7.6 );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.0, 9.2 }, { 9.2, 9.2 }, { 11.4, 11.4 } } );
            dot( 11.8, 11.8, 1.8, aPal.indigo );
            break;

        case GlyphKind::BusEntry:
            aGc.SetPen( mkPen( aPal.indigo, 2.3 ) );
            aGc.StrokeLine( 16.8, 4.0, 16.8, 20.0 );
            aGc.SetPen( greenPen );
            StrokePts( aGc, { { 4.2, 16.8 }, { 10.6, 16.8 }, { 16.6, 10.8 } } );
            dot( 16.8, 10.8, 1.8, aPal.indigo );
            break;

        case GlyphKind::NetLabel:
            // Ocean Teal sleek pointed net-label tag with soft Teal glass fill
            FillPts( aGc, { { 4.0, 7.6 }, { 14.8, 7.6 }, { 20.2, 12.0 }, { 14.8, 16.4 }, { 4.0, 16.4 } }, aPal.tealFill );
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 4.0, 7.6 }, { 14.8, 7.6 }, { 20.2, 12.0 }, { 14.8, 16.4 }, { 4.0, 16.4 } }, true );
            aGc.SetPen( inkThin );
            aGc.StrokeLine( 7.6, 12.0, 13.2, 12.0 );
            dot( 4.0, 12.0, 1.8, aPal.ink );
            break;

        case GlyphKind::GlobalLabel:
            // Cobalt Blue double-chevron global net banner
            FillPts( aGc, { { 3.6, 12.0 }, { 7.6, 7.2 }, { 16.4, 7.2 }, { 20.4, 12.0 }, { 16.4, 16.8 }, { 7.6, 16.8 } }, aPal.blueFill );
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 3.6, 12.0 }, { 7.6, 7.2 }, { 16.4, 7.2 }, { 20.4, 12.0 }, { 16.4, 16.8 }, { 7.6, 16.8 } }, true );
            dot( 12.0, 12.0, 1.8, aPal.ink );
            break;

        case GlyphKind::HierLabel:
            FillPts( aGc, { { 6.0, 7.2 }, { 15.6, 7.2 }, { 20.2, 12.0 }, { 15.6, 16.8 }, { 6.0, 16.8 } }, aPal.indigoFill );
            aGc.SetPen( indigoPen );
            StrokePts( aGc, { { 6.0, 7.2 }, { 15.6, 7.2 }, { 20.2, 12.0 }, { 15.6, 16.8 }, { 6.0, 16.8 } }, true );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 2.8, 12.0, 6.0, 12.0 );
            break;

        case GlyphKind::Junction:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 3.6, 12.0, 20.4, 12.0 );
            aGc.StrokeLine( 12.0, 3.6, 12.0, 20.4 );
            dot( 12.0, 12.0, 4.6, aPal.greenFill );
            dot( 12.0, 12.0, 3.0, aPal.green );
            break;

        case GlyphKind::NoConnect:
            dot( 12.0, 12.0, 7.6, aPal.coralFill );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 7.0, 7.0, 17.0, 17.0 );
            aGc.StrokeLine( 17.0, 7.0, 7.0, 17.0 );
            break;

        case GlyphKind::SubSheet:
            roundedBox( 4.0, 4.4, 13.8, 15.2, 2.2, aPal.ink, aPal.indigoFill, 1.75 );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 17.8, 8.6, 20.8, 8.6 );
            aGc.StrokeLine( 17.8, 12.0, 20.8, 12.0 );
            aGc.StrokeLine( 17.8, 15.4, 20.8, 15.4 );
            aGc.SetPen( inkThin );
            aGc.StrokeLine( 7.2, 9.2, 13.6, 9.2 );
            aGc.StrokeLine( 7.2, 13.0, 11.6, 13.0 );
            break;

        case GlyphKind::EnterSheet:
            roundedBox( 4.0, 4.4, 16.0, 15.2, 2.4, aPal.ink, aPal.blueFill, 1.7 );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 7.4, 12.0, 15.2, 12.0 );
            StrokePts( aGc, { { 12.0, 8.8 }, { 15.6, 12.0 }, { 12.0, 15.2 } } );
            break;

        case GlyphKind::LeaveSheet:
            roundedBox( 4.0, 4.4, 16.0, 15.2, 2.4, aPal.ink, aPal.indigoFill, 1.7 );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 12.0, 15.8, 12.0, 8.2 );
            StrokePts( aGc, { { 8.8, 11.4 }, { 12.0, 7.8 }, { 15.2, 11.4 } } );
            break;

        case GlyphKind::Pin:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 8.6, 12.0, 20.4, 12.0 );
            ringPad( 6.0, 12.0, 2.6, aPal.blue, aPal.blueFill );
            break;

        case GlyphKind::HiddenPin:
            aGc.SetPen( mkPen( aPal.inkMuted, 1.65, wxPENSTYLE_SHORT_DASH ) );
            aGc.StrokeLine( 8.6, 12.0, 20.4, 12.0 );
            ringPad( 6.0, 12.0, 2.6, aPal.inkMuted, aPal.inkSoft );
            break;

        case GlyphKind::PinTable:
            roundedBox( 3.8, 4.4, 16.4, 15.2, 2.2, aPal.ink, aPal.blueFill, 1.7 );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 4.2, 9.2, 19.8, 9.2 );
            aGc.SetPen( inkThin );
            aGc.StrokeLine( 9.2, 9.4, 9.2, 19.2 );
            aGc.StrokeLine( 4.2, 14.2, 19.8, 14.2 );
            break;

        case GlyphKind::Annotate:
            // Clean '#' numbering tag with warm Amber crossbars
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 9.6, 4.6, 7.6, 19.4 );
            aGc.StrokeLine( 16.4, 4.6, 14.4, 19.4 );
            aGc.SetPen( amberPen );
            aGc.StrokeLine( 5.0, 9.0, 19.0, 9.0 );
            aGc.StrokeLine( 4.6, 15.0, 18.6, 15.0 );
            break;

        case GlyphKind::NetHighlight:
            aGc.SetPen( mkPen( aPal.blueFill, 5.2 ) );
            StrokePts( aGc, { { 5.2, 17.6 }, { 10.8, 17.6 }, { 13.4, 6.4 }, { 18.8, 6.4 } } );
            aGc.SetPen( blueBold );
            StrokePts( aGc, { { 5.2, 17.6 }, { 10.8, 17.6 }, { 13.4, 6.4 }, { 18.8, 6.4 } } );
            dot( 5.2, 17.6, 2.1, aPal.blue );
            dot( 18.8, 6.4, 2.1, aPal.blue );
            break;

        case GlyphKind::CrossProbe:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( bluePen );
            aGc.DrawEllipse( 5.8, 5.8, 12.4, 12.4 );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 12.0, 2.6, 12.0, 6.4 );
            aGc.StrokeLine( 12.0, 17.6, 12.0, 21.4 );
            aGc.StrokeLine( 2.6, 12.0, 6.4, 12.0 );
            aGc.StrokeLine( 17.6, 12.0, 21.4, 12.0 );
            dot( 12.0, 12.0, 2.3, aPal.blue );
            break;

        case GlyphKind::BreakWire:
            aGc.SetPen( greenPen );
            aGc.StrokeLine( 3.2, 12.0, 9.0, 12.0 );
            aGc.StrokeLine( 15.0, 12.0, 20.8, 12.0 );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 10.4, 6.4, 13.6, 17.6 );
            break;

        case GlyphKind::SliceWire:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 4.0, 17.5, 10.2, 11.3 );
            aGc.StrokeLine( 13.8, 7.7, 20.0, 4.5 );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 6.0, 5.2, 18.2, 18.8 );
            break;

        case GlyphKind::Simulator:
            roundedBox( 3.6, 4.6, 16.8, 14.8, 2.6, aPal.ink, aPal.greenFill, 1.7 );
            aGc.SetPen( greenPen );
            {
                wxGraphicsPath wave = aGc.CreatePath();
                wave.MoveToPoint( 6.0, 12.0 );
                wave.AddQuadCurveToPoint( 8.8, 6.4, 12.0, 12.0 );
                wave.AddQuadCurveToPoint( 15.2, 17.6, 18.0, 12.0 );
                aGc.StrokePath( wave );
            }
            break;

        case GlyphKind::SimRun:
            FillPts( aGc, { { 7.4, 5.2 }, { 19.2, 12.0 }, { 7.4, 18.8 } }, aPal.greenFill );
            aGc.SetPen( greenPen );
            StrokePts( aGc, { { 7.4, 5.2 }, { 19.2, 12.0 }, { 7.4, 18.8 } }, true );
            break;

        case GlyphKind::SimStop:
            roundedBox( 6.0, 6.0, 12.0, 12.0, 2.4, aPal.coral, aPal.coralFill, 1.85 );
            break;

        case GlyphKind::SimProbe:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 5.0, 19.0, 14.8, 9.2 );
            aGc.SetPen( amberPen );
            StrokePts( aGc, { { 12.6, 7.0 }, { 17.0, 11.4 }, { 19.8, 4.2 } }, true );
            break;

        case GlyphKind::BodyStyle:
            roundedBox( 4.0, 5.0, 16.0, 14.0, 2.4, aPal.ink, aPal.indigoFill, 1.7 );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 12.0, 5.2, 12.0, 18.8 );
            dot( 8.0, 12.0, 1.6, aPal.ink );
            dot( 16.0, 12.0, 1.6, aPal.indigo );
            break;

        // ===================== GRAPHIC & DIMENSION DRAWING =====================
        case GlyphKind::DrawLine:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 5.6, 18.4, 18.4, 5.6 );
            ringPad( 5.4, 18.6, 2.0, aPal.blue, aPal.blueFill );
            ringPad( 18.6, 5.4, 2.0, aPal.blue, aPal.blueFill );
            break;

        case GlyphKind::DrawPoly:
            FillPts( aGc, { { 6.0, 5.0 }, { 18.5, 7.6 }, { 16.6, 18.8 }, { 5.0, 16.2 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 6.0, 5.0 }, { 18.5, 7.6 }, { 16.6, 18.8 }, { 5.0, 16.2 } }, true );
            dot( 6.0, 5.0, 1.6, aPal.blue );
            dot( 18.5, 7.6, 1.6, aPal.blue );
            dot( 16.6, 18.8, 1.6, aPal.blue );
            dot( 5.0, 16.2, 1.6, aPal.blue );
            break;

        case GlyphKind::DrawRect:
            roundedBox( 4.4, 5.6, 15.2, 12.8, 2.2, aPal.ink, aPal.blueFill, 1.8 );
            dot( 4.8, 6.0, 1.4, aPal.blue );
            dot( 19.2, 18.0, 1.4, aPal.blue );
            break;

        case GlyphKind::DrawCircle:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.tealFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 4.6, 4.6, 14.8, 14.8 );
            dot( 12.0, 12.0, 1.8, aPal.teal );
            break;

        case GlyphKind::DrawArc:
        {
            aGc.SetPen( bluePen );
            wxGraphicsPath arc = aGc.CreatePath();
            arc.AddArc( 17.5, 17.5, 12.5, kPi, kPi * 1.5, true );
            aGc.StrokePath( arc );
            ringPad( 5.0, 17.5, 1.9, aPal.ink, aPal.blueFill );
            ringPad( 17.5, 5.0, 1.9, aPal.ink, aPal.blueFill );
            dot( 17.5, 17.5, 1.6, aPal.teal );
            break;
        }

        case GlyphKind::DrawBezier:
        {
            aGc.SetPen( bluePen );
            wxGraphicsPath bez = aGc.CreatePath();
            bez.MoveToPoint( 4.8, 18.0 );
            bez.AddCurveToPoint( 6.0, 5.5, 18.0, 18.5, 19.2, 6.0 );
            aGc.StrokePath( bez );
            ringPad( 4.8, 18.0, 1.9, aPal.ink, aPal.blueFill );
            ringPad( 19.2, 6.0, 1.9, aPal.ink, aPal.blueFill );
            break;
        }

        case GlyphKind::DrawDim:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 4.6, 6.0, 4.6, 18.0 );
            aGc.StrokeLine( 19.4, 6.0, 19.4, 18.0 );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 5.2, 12.0, 18.8, 12.0 );
            StrokePts( aGc, { { 8.0, 9.4 }, { 5.2, 12.0 }, { 8.0, 14.6 } } );
            StrokePts( aGc, { { 16.0, 9.4 }, { 18.8, 12.0 }, { 16.0, 14.6 } } );
            break;

        case GlyphKind::DrawText:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 5.4, 5.6, 18.6, 5.6 );
            aGc.StrokeLine( 5.4, 5.6, 5.4, 8.2 );
            aGc.StrokeLine( 18.6, 5.6, 18.6, 8.2 );
            aGc.StrokeLine( 12.0, 5.6, 12.0, 18.8 );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 8.8, 18.8, 15.2, 18.8 );
            break;

        case GlyphKind::DrawTextBox:
            roundedBox( 4.0, 4.8, 16.0, 14.4, 2.4, aPal.blue, aPal.blueFill, 1.7 );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 8.4, 8.6, 15.6, 8.6 );
            aGc.StrokeLine( 12.0, 8.6, 12.0, 15.6 );
            break;

        case GlyphKind::DrawImage:
            roundedBox( 3.8, 4.8, 16.4, 14.4, 2.4, aPal.ink, aPal.tealFill, 1.7 );
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 5.2, 16.6 }, { 9.8, 11.4 }, { 13.2, 14.8 }, { 15.8, 12.2 }, { 18.8, 16.6 } } );
            dot( 15.6, 8.6, 1.6, aPal.amber );
            break;

        case GlyphKind::ChamferFillet:
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.8, 19.2 }, { 4.8, 10.0 } } );
            StrokePts( aGc, { { 14.0, 4.8 }, { 19.2, 4.8 } } );
            aGc.SetPen( blueBold );
            {
                wxGraphicsPath curve = aGc.CreatePath();
                curve.MoveToPoint( 4.8, 10.0 );
                curve.AddQuadCurveToPoint( 4.8, 4.8, 14.0, 4.8 );
                aGc.StrokePath( curve );
            }
            break;

        case GlyphKind::Table:
            roundedBox( 3.8, 4.4, 16.4, 15.2, 2.2, aPal.ink, aPal.tealFill, 1.7 );
            aGc.SetPen( tealPen );
            aGc.StrokeLine( 4.2, 9.4, 19.8, 9.4 );
            aGc.SetPen( inkThin );
            aGc.StrokeLine( 4.2, 14.4, 19.8, 14.4 );
            aGc.StrokeLine( 10.2, 9.4, 10.2, 19.2 );
            break;

        // ===================== FILE / IMPORT / EXPORT / LIBS =====================
        case GlyphKind::NewFile:
            FillPts( aGc, { { 5.6, 3.6 }, { 14.2, 3.6 }, { 18.4, 7.8 }, { 18.4, 20.4 }, { 5.6, 20.4 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 5.6, 3.6 }, { 14.2, 3.6 }, { 18.4, 7.8 }, { 18.4, 20.4 }, { 5.6, 20.4 } }, true );
            StrokePts( aGc, { { 14.2, 3.6 }, { 14.2, 7.8 }, { 18.4, 7.8 } } );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 11.2, 12.0, 16.8 );
            aGc.StrokeLine( 9.2, 14.0, 14.8, 14.0 );
            break;

        case GlyphKind::OpenFolder:
            FillPts( aGc, { { 3.4, 6.2 }, { 9.8, 6.2 }, { 11.8, 8.4 }, { 20.6, 8.4 }, { 20.6, 18.8 }, { 3.4, 18.8 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 3.4, 6.2 }, { 9.8, 6.2 }, { 11.8, 8.4 }, { 20.6, 8.4 }, { 20.6, 18.8 }, { 3.4, 18.8 } }, true );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 4.2, 11.4, 19.8, 11.4 );
            break;

        case GlyphKind::RecentClock:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 4.2, 4.2, 15.6, 15.6 );
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 12.0, 7.6 }, { 12.0, 12.2 }, { 15.6, 14.0 } } );
            break;

        case GlyphKind::Save:
            FillPts( aGc, { { 4.2, 4.2 }, { 16.4, 4.2 }, { 19.8, 7.6 }, { 19.8, 19.8 }, { 4.2, 19.8 } }, aPal.greenFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.2, 4.2 }, { 16.4, 4.2 }, { 19.8, 7.6 }, { 19.8, 19.8 }, { 4.2, 19.8 } }, true );
            StrokePts( aGc, { { 7.6, 4.2 }, { 7.6, 9.0 }, { 15.2, 9.0 }, { 15.2, 4.2 } } );
            roundedBox( 7.4, 13.0, 9.2, 6.8, 1.2, aPal.green, aPal.greenFill, 1.65 );
            break;

        case GlyphKind::SaveAs:
            FillPts( aGc, { { 4.0, 4.2 }, { 15.0, 4.2 }, { 18.2, 7.4 }, { 18.2, 18.8 }, { 4.0, 18.8 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.0, 4.2 }, { 15.0, 4.2 }, { 18.2, 7.4 }, { 18.2, 18.8 }, { 4.0, 18.8 } }, true );
            StrokePts( aGc, { { 7.2, 4.2 }, { 7.2, 8.6 }, { 14.0, 8.6 }, { 14.0, 4.2 } } );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 13.8, 20.2, 20.0, 14.0 );
            break;

        case GlyphKind::SaveAll:
            roundedBox( 6.6, 3.8, 13.4, 13.4, 2.0, aPal.inkMuted, aPal.greenFill, 1.55 );
            roundedBox( 4.0, 6.8, 13.4, 13.4, 2.0, aPal.ink, aPal.greenFill, 1.75 );
            aGc.SetPen( greenPen );
            aGc.StrokeLine( 7.4, 14.6, 14.0, 14.6 );
            break;

        case GlyphKind::ImportDxf:
            // Non-orthogonal chamfered PCB DXF outline with soft Cobalt Blue glow + crisp downward import arrow!
            FillPts( aGc, { { 4.2, 8.2 }, { 8.4, 4.4 }, { 19.6, 4.4 }, { 19.6, 19.4 }, { 4.2, 19.4 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.2, 8.2 }, { 8.4, 4.4 }, { 19.6, 4.4 }, { 19.6, 19.4 }, { 4.2, 19.4 } }, true );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 7.6, 12.0, 15.4 );
            StrokePts( aGc, { { 9.0, 12.6 }, { 12.0, 15.8 }, { 15.0, 12.6 } } );
            dot( 6.6, 17.0, 1.4, aPal.amber );
            break;

        case GlyphKind::ImportProject:
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.2, 14.4 }, { 4.2, 19.2 }, { 19.8, 19.2 }, { 19.8, 14.4 } } );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 4.0, 12.0, 14.4 );
            StrokePts( aGc, { { 8.4, 10.8 }, { 12.0, 14.6 }, { 15.6, 10.8 } } );
            break;

        case GlyphKind::ExportFile:
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.2, 14.4 }, { 4.2, 19.2 }, { 19.8, 19.2 }, { 19.8, 14.4 } } );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 14.6, 12.0, 4.4 );
            StrokePts( aGc, { { 8.4, 8.0 }, { 12.0, 4.2 }, { 15.6, 8.0 } } );
            break;

        case GlyphKind::ExportPdf:
            FillPts( aGc, { { 5.4, 3.6 }, { 14.2, 3.6 }, { 18.6, 8.0 }, { 18.6, 20.4 }, { 5.4, 20.4 } }, aPal.coralFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 5.4, 3.6 }, { 14.2, 3.6 }, { 18.6, 8.0 }, { 18.6, 20.4 }, { 5.4, 20.4 } }, true );
            StrokePts( aGc, { { 14.2, 3.6 }, { 14.2, 8.0 }, { 18.6, 8.0 } } );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 8.6, 13.0, 15.4, 13.0 );
            aGc.StrokeLine( 8.6, 16.4, 13.2, 16.4 );
            break;

        case GlyphKind::ExportBom:
            roundedBox( 4.0, 4.2, 16.0, 15.6, 2.2, aPal.ink, aPal.tealFill, 1.7 );
            aGc.SetPen( tealPen );
            aGc.StrokeLine( 4.4, 9.0, 19.6, 9.0 );
            aGc.SetPen( inkThin );
            aGc.StrokeLine( 7.2, 12.8, 16.8, 12.8 );
            aGc.StrokeLine( 7.2, 16.2, 14.4, 16.2 );
            break;

        case GlyphKind::ExportGerber:
            FillPts( aGc, { { 12.0, 3.6 }, { 19.6, 7.6 }, { 19.6, 16.4 }, { 12.0, 20.4 }, { 4.4, 16.4 }, { 4.4, 7.6 } }, aPal.amberFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 12.0, 3.6 }, { 19.6, 7.6 }, { 19.6, 16.4 }, { 12.0, 20.4 }, { 4.4, 16.4 }, { 4.4, 7.6 } }, true );
            aGc.SetPen( amberPen );
            StrokePts( aGc, { { 4.4, 7.6 }, { 12.0, 11.6 }, { 19.6, 7.6 } } );
            aGc.StrokeLine( 12.0, 11.6, 12.0, 20.4 );
            break;

        case GlyphKind::ExportNetlist:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 6.6, 7.2, 17.4, 12.0 );
            aGc.StrokeLine( 6.6, 16.8, 17.4, 12.0 );
            ringPad( 6.2, 7.2, 2.2, aPal.blue, aPal.blueFill );
            ringPad( 6.2, 16.8, 2.2, aPal.teal, aPal.tealFill );
            ringPad( 17.8, 12.0, 2.4, aPal.green, aPal.greenFill );
            break;

        case GlyphKind::PrintDoc:
            roundedBox( 4.0, 9.2, 16.0, 7.6, 2.0, aPal.ink, aPal.blueFill, 1.7 );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 7.4, 9.2 }, { 7.4, 4.6 }, { 16.6, 4.6 }, { 16.6, 9.2 } } );
            roundedBox( 7.4, 13.8, 9.2, 5.8, 1.0, aPal.ink, aPal.inkSoft, 1.6 );
            dot( 16.8, 11.8, 1.1, aPal.blue );
            break;

        case GlyphKind::SheetSetup:
            roundedBox( 3.4, 5.0, 17.2, 14.0, 2.0, aPal.ink, aPal.inkSoft, 1.7 );
            roundedBox( 12.8, 13.4, 7.4, 5.2, 1.0, aPal.blue, aPal.blueFill, 1.55 );
            break;

        case GlyphKind::Datasheet:
            FillPts( aGc, { { 5.4, 3.6 }, { 14.4, 3.6 }, { 18.6, 7.8 }, { 18.6, 20.4 }, { 5.4, 20.4 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 5.4, 3.6 }, { 14.4, 3.6 }, { 18.6, 7.8 }, { 18.6, 20.4 }, { 5.4, 20.4 } }, true );
            StrokePts( aGc, { { 14.4, 3.6 }, { 14.4, 7.8 }, { 18.6, 7.8 } } );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 8.4, 12.2, 15.6, 12.2 );
            aGc.StrokeLine( 8.4, 15.8, 13.6, 15.8 );
            break;

        case GlyphKind::Library:
            // Sleek cylindrical database / parts library in Royal Indigo
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.indigoFill ) ) );
            aGc.SetPen( indigoPen );
            aGc.DrawEllipse( 4.8, 4.0, 14.4, 4.6 );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 4.8, 6.3, 4.8, 17.6 );
            aGc.StrokeLine( 19.2, 6.3, 19.2, 17.6 );
            {
                wxGraphicsPath db = aGc.CreatePath();
                db.MoveToPoint( 4.8, 11.8 );
                db.AddCurveToPoint( 4.8, 14.8, 19.2, 14.8, 19.2, 11.8 );
                db.MoveToPoint( 4.8, 17.6 );
                db.AddCurveToPoint( 4.8, 20.6, 19.2, 20.6, 19.2, 17.6 );
                aGc.StrokePath( db );
            }
            break;

        case GlyphKind::LibraryTable:
            roundedBox( 4.0, 4.4, 16.0, 15.2, 2.2, aPal.ink, aPal.indigoFill, 1.7 );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 4.4, 9.4, 19.6, 9.4 );
            aGc.StrokeLine( 10.0, 9.4, 10.0, 19.2 );
            aGc.StrokeLine( 4.4, 14.4, 19.6, 14.4 );
            break;

        case GlyphKind::SyncEco:
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 4.4, 8.6 }, { 19.0, 8.6 }, { 15.4, 5.0 } } );
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 19.6, 15.4 }, { 5.0, 15.4 }, { 8.6, 19.0 } } );
            break;

        case GlyphKind::UpdateToPcb:
            roundedBox( 4.0, 4.6, 16.0, 14.8, 2.6, aPal.ink, aPal.greenFill, 1.7 );
            aGc.SetPen( greenPen );
            aGc.StrokeLine( 7.4, 12.0, 16.2, 12.0 );
            StrokePts( aGc, { { 12.8, 8.6 }, { 16.4, 12.0 }, { 12.8, 15.4 } } );
            break;

        case GlyphKind::UpdateToSch:
            roundedBox( 4.0, 4.6, 16.0, 14.8, 2.6, aPal.ink, aPal.blueFill, 1.7 );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 16.6, 12.0, 7.8, 12.0 );
            StrokePts( aGc, { { 11.2, 8.6 }, { 7.6, 12.0 }, { 11.2, 15.4 } } );
            break;

        case GlyphKind::ExitClose:
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 11.6, 4.4 }, { 5.0, 4.4 }, { 5.0, 19.6 }, { 11.6, 19.6 } } );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 10.6, 12.0, 19.4, 12.0 );
            StrokePts( aGc, { { 16.0, 8.6 }, { 19.6, 12.0 }, { 16.0, 15.4 } } );
            break;

        // ===================== EDIT / CLIPBOARD / SEARCH / ZOOM / GRID =====================
        case GlyphKind::Undo:
        {
            aGc.SetPen( bluePen );
            wxGraphicsPath arc = aGc.CreatePath();
            arc.MoveToPoint( 5.4, 9.6 );
            arc.AddLineToPoint( 14.0, 9.6 );
            arc.AddArc( 14.0, 14.2, 4.6, -kPi * 0.5, kPi * 0.5, true );
            arc.AddLineToPoint( 9.6, 18.8 );
            aGc.StrokePath( arc );
            StrokePts( aGc, { { 8.6, 6.2 }, { 5.0, 9.6 }, { 8.6, 13.0 } } );
            break;
        }

        case GlyphKind::Redo:
        {
            aGc.SetPen( bluePen );
            wxGraphicsPath arc = aGc.CreatePath();
            arc.MoveToPoint( 18.6, 9.6 );
            arc.AddLineToPoint( 10.0, 9.6 );
            arc.AddArc( 10.0, 14.2, 4.6, -kPi * 0.5, kPi * 0.5, false );
            arc.AddLineToPoint( 14.4, 18.8 );
            aGc.StrokePath( arc );
            StrokePts( aGc, { { 15.4, 6.2 }, { 19.0, 9.6 }, { 15.4, 13.0 } } );
            break;
        }

        case GlyphKind::Cut:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 8.2, 8.6, 19.2, 17.8 );
            aGc.StrokeLine( 8.2, 15.4, 19.2, 6.2 );
            ringPad( 6.4, 7.6, 2.5, aPal.ink, aPal.coralFill );
            ringPad( 6.4, 16.4, 2.5, aPal.ink, aPal.coralFill );
            dot( 12.8, 12.0, 1.3, aPal.coral );
            break;

        case GlyphKind::Copy:
            roundedBox( 8.6, 4.0, 11.2, 13.4, 2.2, aPal.inkMuted, aPal.inkSoft, 1.65 );
            roundedBox( 4.2, 7.2, 11.2, 13.4, 2.2, aPal.ink, aPal.blueFill, 1.75 );
            break;

        case GlyphKind::Paste:
            // Minimalist Apple Clipboard (clean neutral board + slate sheet + sleek top clip)
            roundedBox( 5.4, 5.4, 13.2, 15.4, 2.4, aPal.ink, aPal.inkSoft, 1.75 );
            roundedBox( 8.8, 3.2, 6.4, 3.8, 1.4, aPal.ink, aPal.blueFill, 1.65 );
            aGc.SetPen( mutedThin );
            aGc.StrokeLine( 8.6, 11.6, 15.4, 11.6 );
            aGc.StrokeLine( 8.6, 15.2, 13.6, 15.2 );
            break;

        case GlyphKind::PasteSpecial:
            // Minimalist Apple Clipboard with Ocean Teal tinted sheet + glowing 4-point Sparkle badge (NO R42!)
            roundedBox( 4.6, 5.2, 12.6, 14.8, 2.4, aPal.ink, aPal.tealFill, 1.7 );
            roundedBox( 7.8, 3.2, 6.2, 3.6, 1.3, aPal.teal, aPal.tealFill, 1.6 );
            aGc.SetPen( tealPen );
            aGc.StrokeLine( 7.6, 11.2, 13.6, 11.2 );
            aGc.StrokeLine( 7.6, 14.6, 11.6, 14.6 );
            // Crisp Apple Sparkle badge at bottom-right
            DrawSparkle4( aGc, 17.6, 16.8, 4.2, aPal.teal );
            break;

        case GlyphKind::Duplicate:
            roundedBox( 8.2, 4.0, 11.4, 13.4, 2.2, aPal.inkMuted, aPal.indigoFill, 1.65 );
            roundedBox( 4.2, 7.2, 11.4, 13.4, 2.2, aPal.ink, aPal.indigoFill, 1.75 );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 9.9, 11.2, 9.9, 16.6 );
            aGc.StrokeLine( 7.2, 13.9, 12.6, 13.9 );
            break;

        case GlyphKind::DeleteTrash:
            // Sleek Apple trash bin in Coral Rose
            roundedBox( 6.4, 7.2, 11.2, 13.0, 2.2, aPal.coral, aPal.coralFill, 1.75 );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 4.4, 7.2, 19.6, 7.2 );
            StrokePts( aGc, { { 9.2, 7.2 }, { 9.8, 4.4 }, { 14.2, 4.4 }, { 14.8, 7.2 } } );
            aGc.SetPen( mkPen( aPal.coral, 1.45 ) );
            aGc.StrokeLine( 10.0, 10.6, 10.0, 17.0 );
            aGc.StrokeLine( 14.0, 10.6, 14.0, 17.0 );
            break;

        case GlyphKind::EditPen:
            FillPts( aGc, { { 5.2, 18.8 }, { 6.6, 14.0 }, { 15.8, 4.8 }, { 19.2, 8.2 }, { 10.0, 17.4 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 5.2, 18.8 }, { 6.6, 14.0 }, { 15.8, 4.8 }, { 19.2, 8.2 }, { 10.0, 17.4 } }, true );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 13.6, 7.0, 17.0, 10.4 );
            break;

        case GlyphKind::Swap:
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 4.6, 8.8 }, { 19.0, 8.8 }, { 15.4, 5.2 } } );
            aGc.SetPen( bluePen );
            StrokePts( aGc, { { 19.4, 15.2 }, { 5.0, 15.2 }, { 8.6, 18.8 } } );
            break;

        case GlyphKind::FindSearch:
            // Apple Spotlight magnifier: neutral bezel, luminous Cobalt Blue glass lens, glowing target dot
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 4.2, 4.2, 12.2, 12.2 );
            aGc.SetPen( mkPen( aPal.ink, 2.2 ) );
            aGc.StrokeLine( 14.8, 14.8, 19.8, 19.8 );
            dot( 10.3, 10.3, 2.0, aPal.blue );
            break;

        case GlyphKind::FindReplace:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.tealFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 3.8, 3.8, 11.4, 11.4 );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 13.6, 13.6, 17.6, 17.6 );
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 14.8, 19.2 }, { 20.0, 19.2 }, { 17.8, 17.0 } } );
            break;

        case GlyphKind::ZoomGeneric:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 4.2, 4.2, 12.2, 12.2 );
            aGc.SetPen( mkPen( aPal.ink, 2.2 ) );
            aGc.StrokeLine( 14.8, 14.8, 19.8, 19.8 );
            aGc.SetPen( bluePen );
            {
                wxGraphicsPath gl = aGc.CreatePath();
                gl.AddArc( 10.3, 10.3, 3.4, -kPi * 0.85, -kPi * 0.25, true );
                aGc.StrokePath( gl );
            }
            break;

        case GlyphKind::ZoomSelection:
            // Sleek magnifier with Cobalt Blue focus frame inside lens (replaces ugly blue triangle magnifier!)
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 4.0, 4.0, 12.6, 12.6 );
            aGc.SetPen( mkPen( aPal.ink, 2.2 ) );
            aGc.StrokeLine( 15.0, 15.0, 20.0, 20.0 );
            roundedBox( 7.6, 7.6, 5.4, 5.4, 1.2, aPal.blue, wxColour( 0, 0, 0, 0 ), 1.55 );
            break;

        case GlyphKind::ZoomIn:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 4.0, 4.0, 12.6, 12.6 );
            aGc.SetPen( mkPen( aPal.ink, 2.2 ) );
            aGc.StrokeLine( 15.0, 15.0, 20.0, 20.0 );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 10.3, 7.5, 10.3, 13.1 );
            aGc.StrokeLine( 7.5, 10.3, 13.1, 10.3 );
            break;

        case GlyphKind::ZoomOut:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( inkPen );
            aGc.DrawEllipse( 4.0, 4.0, 12.6, 12.6 );
            aGc.SetPen( mkPen( aPal.ink, 2.2 ) );
            aGc.StrokeLine( 15.0, 15.0, 20.0, 20.0 );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 7.5, 10.3, 13.1, 10.3 );
            break;

        case GlyphKind::ZoomFit:
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 4.2, 8.6 }, { 4.2, 4.2 }, { 8.6, 4.2 } } );
            StrokePts( aGc, { { 15.4, 4.2 }, { 19.8, 4.2 }, { 19.8, 8.6 } } );
            StrokePts( aGc, { { 4.2, 15.4 }, { 4.2, 19.8 }, { 8.6, 19.8 } } );
            StrokePts( aGc, { { 15.4, 19.8 }, { 19.8, 19.8 }, { 19.8, 15.4 } } );
            roundedBox( 8.2, 8.2, 7.6, 7.6, 1.8, aPal.blue, aPal.blueFill, 1.65 );
            break;

        case GlyphKind::GridMatrix:
            // Crisp 3x3 precision dot matrix with glowing Ocean Teal center origin node (NO pixel arrows!)
            dot( 12.0, 12.0, 3.8, aPal.tealFill );
            for( int gy = 0; gy < 3; ++gy )
            {
                for( int gx = 0; gx < 3; ++gx )
                {
                    const double px = 6.0 + gx * 6.0;
                    const double py = 6.0 + gy * 6.0;
                    if( gx == 1 && gy == 1 )
                        dot( px, py, 2.15, aPal.teal );
                    else
                        dot( px, py, 1.45, aPal.ink );
                }
            }
            break;

        case GlyphKind::FilterFunnel:
            FillPts( aGc, { { 4.0, 5.2 }, { 20.0, 5.2 }, { 14.0, 12.2 }, { 14.0, 19.2 }, { 10.0, 17.4 }, { 10.0, 12.2 } }, aPal.tealFill );
            aGc.SetPen( tealPen );
            StrokePts( aGc, { { 4.0, 5.2 }, { 20.0, 5.2 }, { 14.0, 12.2 }, { 14.0, 19.2 }, { 10.0, 17.4 }, { 10.0, 12.2 } }, true );
            break;

        // ===================== VERIFICATION / SETTINGS / TOOLS / MISC =====================
        case GlyphKind::CheckErc:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.greenFill ) ) );
            aGc.SetPen( greenPen );
            aGc.DrawEllipse( 3.8, 3.8, 16.4, 16.4 );
            aGc.SetPen( mkPen( aPal.green, 2.1 ) );
            StrokePts( aGc, { { 8.2, 12.2 }, { 11.0, 15.0 }, { 16.2, 9.2 } } );
            break;

        case GlyphKind::CheckDrc:
            // Rounded shield / badge with Amber/Blue verification check
            FillPts( aGc, { { 12.0, 3.4 }, { 19.4, 6.6 }, { 19.4, 12.6 }, { 12.0, 20.4 }, { 4.6, 12.6 }, { 4.6, 6.6 } }, aPal.amberFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 12.0, 3.4 }, { 19.4, 6.6 }, { 19.4, 12.6 }, { 12.0, 20.4 }, { 4.6, 12.6 }, { 4.6, 6.6 } }, true );
            aGc.SetPen( amberPen );
            StrokePts( aGc, { { 8.6, 11.8 }, { 11.2, 14.4 }, { 15.8, 9.2 } } );
            break;

        case GlyphKind::CheckOk:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.greenFill ) ) );
            aGc.SetPen( greenPen );
            aGc.DrawEllipse( 4.0, 4.0, 16.0, 16.0 );
            StrokePts( aGc, { { 8.2, 12.2 }, { 11.0, 15.0 }, { 16.0, 9.4 } } );
            break;

        case GlyphKind::CancelX:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.coralFill ) ) );
            aGc.SetPen( coralPen );
            aGc.DrawEllipse( 4.0, 4.0, 16.0, 16.0 );
            aGc.StrokeLine( 9.0, 9.0, 15.0, 15.0 );
            aGc.StrokeLine( 15.0, 9.0, 9.0, 15.0 );
            break;

        case GlyphKind::SettingsGear:
            aGc.SetPen( inkPen );
            for( int t = 0; t < 8; ++t )
            {
                const double ang = static_cast<double>( t ) * ( kPi * 0.25 );
                const double cs  = std::cos( ang );
                const double sn  = std::sin( ang );
                aGc.StrokeLine( 12.0 + 5.6 * cs, 12.0 + 5.6 * sn,
                                12.0 + 8.6 * cs, 12.0 + 8.6 * sn );
            }
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.DrawEllipse( 6.4, 6.4, 11.2, 11.2 );
            ringPad( 12.0, 12.0, 2.5, aPal.blue, aPal.blueFill );
            break;

        case GlyphKind::ToolsSliders:
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 4.4, 7.0, 19.6, 7.0 );
            aGc.StrokeLine( 4.4, 12.0, 19.6, 12.0 );
            aGc.StrokeLine( 4.4, 17.0, 19.6, 17.0 );
            ringPad( 9.0, 7.0, 2.1, aPal.blue, aPal.blueFill );
            ringPad( 15.4, 12.0, 2.1, aPal.teal, aPal.tealFill );
            ringPad( 8.6, 17.0, 2.1, aPal.amber, aPal.amberFill );
            break;

        case GlyphKind::HotkeysCmd:
            roundedBox( 4.2, 4.2, 5.0, 5.0, 2.2, aPal.indigo, aPal.indigoFill, 1.7 );
            roundedBox( 14.8, 4.2, 5.0, 5.0, 2.2, aPal.indigo, aPal.indigoFill, 1.7 );
            roundedBox( 4.2, 14.8, 5.0, 5.0, 2.2, aPal.indigo, aPal.indigoFill, 1.7 );
            roundedBox( 14.8, 14.8, 5.0, 5.0, 2.2, aPal.indigo, aPal.indigoFill, 1.7 );
            roundedBox( 9.2, 9.2, 5.6, 5.6, 0.8, aPal.ink, aPal.indigoFill, 1.7 );
            break;

        case GlyphKind::Refresh:
        {
            aGc.SetPen( bluePen );
            wxGraphicsPath arc = aGc.CreatePath();
            arc.AddArc( 12.0, 12.0, 6.8, 0.35, 5.55, true );
            aGc.StrokePath( arc );
            StrokePts( aGc, { { 18.2, 4.4 }, { 17.6, 8.2 }, { 13.8, 7.8 } } );
            break;
        }

        case GlyphKind::HelpQuestion:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( bluePen );
            aGc.DrawEllipse( 4.0, 4.0, 16.0, 16.0 );
            aGc.SetPen( inkPen );
            {
                wxGraphicsPath q = aGc.CreatePath();
                q.MoveToPoint( 9.4, 9.4 );
                q.AddArc( 12.0, 9.4, 2.6, kPi, 0.0, true );
                q.AddQuadCurveToPoint( 14.6, 12.0, 12.0, 13.0 );
                q.AddLineToPoint( 12.0, 14.0 );
                aGc.StrokePath( q );
            }
            dot( 12.0, 16.6, 1.15, aPal.blue );
            break;

        case GlyphKind::InfoCircle:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.blueFill ) ) );
            aGc.SetPen( bluePen );
            aGc.DrawEllipse( 4.0, 4.0, 16.0, 16.0 );
            dot( 12.0, 8.2, 1.25, aPal.blue );
            aGc.SetPen( inkPen );
            aGc.StrokeLine( 12.0, 11.4, 12.0, 16.6 );
            break;

        case GlyphKind::UnitRuler:
            roundedBox( 3.6, 7.4, 16.8, 9.2, 2.0, aPal.ink, aPal.tealFill, 1.7 );
            aGc.SetPen( tealPen );
            aGc.StrokeLine( 7.6, 7.6, 7.6, 11.8 );
            aGc.StrokeLine( 12.0, 7.6, 12.0, 13.0 );
            aGc.StrokeLine( 16.4, 7.6, 16.4, 11.8 );
            break;

        case GlyphKind::RayTracing:
            aGc.SetBrush( aGc.CreateBrush( wxBrush( aPal.amberFill ) ) );
            aGc.SetPen( amberPen );
            aGc.DrawEllipse( 7.8, 7.8, 8.4, 8.4 );
            for( int t = 0; t < 8; ++t )
            {
                const double ang = static_cast<double>( t ) * ( kPi * 0.25 );
                aGc.StrokeLine( 12.0 + 6.4 * std::cos( ang ), 12.0 + 6.4 * std::sin( ang ),
                                12.0 + 9.0 * std::cos( ang ), 12.0 + 9.0 * std::sin( ang ) );
            }
            break;

        case GlyphKind::Axis3D:
            FillPts( aGc, { { 12.0, 3.8 }, { 19.2, 7.8 }, { 12.0, 11.8 }, { 4.8, 7.8 } }, aPal.blueFill );
            aGc.SetPen( inkPen );
            StrokePts( aGc, { { 12.0, 3.8 }, { 19.2, 7.8 }, { 19.2, 16.2 }, { 12.0, 20.2 }, { 4.8, 16.2 }, { 4.8, 7.8 } }, true );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 11.8, 12.0, 20.2 );
            break;

        case GlyphKind::ArrowUp:
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 18.8, 12.0, 5.4 );
            StrokePts( aGc, { { 7.0, 10.2 }, { 12.0, 5.0 }, { 17.0, 10.2 } } );
            break;

        case GlyphKind::ArrowDown:
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 5.2, 12.0, 18.6 );
            StrokePts( aGc, { { 7.0, 13.8 }, { 12.0, 19.0 }, { 17.0, 13.8 } } );
            break;

        case GlyphKind::ArrowLeft:
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 18.8, 12.0, 5.4, 12.0 );
            StrokePts( aGc, { { 10.2, 7.0 }, { 5.0, 12.0 }, { 10.2, 17.0 } } );
            break;

        case GlyphKind::ArrowRight:
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 5.2, 12.0, 18.6, 12.0 );
            StrokePts( aGc, { { 13.8, 7.0 }, { 19.0, 12.0 }, { 13.8, 17.0 } } );
            break;

        case GlyphKind::PlusSign:
            dot( 12.0, 12.0, 7.4, aPal.blueFill );
            aGc.SetPen( blueBold );
            aGc.StrokeLine( 12.0, 7.4, 12.0, 16.6 );
            aGc.StrokeLine( 7.4, 12.0, 16.6, 12.0 );
            break;

        // ===================== GIT STATUS BADGES =====================
        case GlyphKind::GitClean:
            dot( 12.0, 12.0, 7.2, aPal.greenFill );
            aGc.SetPen( greenPen );
            StrokePts( aGc, { { 8.4, 12.2 }, { 11.0, 14.8 }, { 15.8, 9.4 } } );
            break;

        case GlyphKind::GitModified:
            dot( 12.0, 12.0, 7.2, aPal.amberFill );
            dot( 12.0, 12.0, 3.4, aPal.amber );
            break;

        case GlyphKind::GitAdded:
            dot( 12.0, 12.0, 7.2, aPal.greenFill );
            aGc.SetPen( greenPen );
            aGc.StrokeLine( 12.0, 8.2, 12.0, 15.8 );
            aGc.StrokeLine( 8.2, 12.0, 15.8, 12.0 );
            break;

        case GlyphKind::GitDeleted:
            dot( 12.0, 12.0, 7.2, aPal.coralFill );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 8.2, 12.0, 15.8, 12.0 );
            break;

        case GlyphKind::GitConflict:
            dot( 12.0, 12.0, 7.2, aPal.coralFill );
            aGc.SetPen( coralPen );
            aGc.StrokeLine( 12.0, 7.8, 12.0, 12.8 );
            dot( 12.0, 15.8, 1.25, aPal.coral );
            break;

        case GlyphKind::GitAhead:
            dot( 12.0, 12.0, 7.2, aPal.blueFill );
            aGc.SetPen( bluePen );
            aGc.StrokeLine( 12.0, 15.8, 12.0, 8.2 );
            StrokePts( aGc, { { 9.0, 11.0 }, { 12.0, 8.0 }, { 15.0, 11.0 } } );
            break;

        case GlyphKind::GitBehind:
            dot( 12.0, 12.0, 7.2, aPal.indigoFill );
            aGc.SetPen( indigoPen );
            aGc.StrokeLine( 12.0, 8.2, 12.0, 15.8 );
            StrokePts( aGc, { { 9.0, 13.0 }, { 12.0, 16.0 }, { 15.0, 13.0 } } );
            break;

        case GlyphKind::None:
        default:
            break;
    }
}

wxBitmap RenderSupersampledGlyphBitmap( GlyphKind          aKind,
                                        LIXTEEN_THEME_MODE aMode,
                                        int                aTargetPx,
                                        bool               aDisabled )
{
    const int sz       = std::clamp( aTargetPx, 12, 64 );
    const int super    = ( sz <= 32 ) ? 2 : 1;
    const int canvasSz = sz * super;

    wxImage img( canvasSz, canvasSz, true );
    img.InitAlpha();
    if( unsigned char* alpha = img.GetAlpha() )
    {
        std::memset( alpha, 0, static_cast<size_t>( canvasSz ) * static_cast<size_t>( canvasSz ) );
    }

    {
        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( img ) );
        if( !gc )
            return wxNullBitmap;

        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetInterpolationQuality( wxINTERPOLATION_BEST );

        const double scale = static_cast<double>( canvasSz ) / 24.0;
        gc->Scale( scale, scale );

        const DuotonePalette pal = BuildDuotonePalette( aMode, aDisabled );
        RenderGlyphOn24Grid( *gc, aKind, pal );
    }

    if( super > 1 )
    {
        img = img.Scale( sz, sz, wxIMAGE_QUALITY_BOX_AVERAGE );
    }

    return wxBitmap( img, 32 );
}

struct VectorCacheKey
{
    std::uint16_t glyph    = 0;
    std::uint8_t  mode     = 0;
    std::uint8_t  disabled = 0;
    std::uint16_t height   = 16;

    bool operator==( const VectorCacheKey& o ) const noexcept
    {
        return glyph == o.glyph && mode == o.mode && disabled == o.disabled && height == o.height;
    }
};

struct VectorCacheKeyHash
{
    size_t operator()( const VectorCacheKey& k ) const noexcept
    {
        const std::uint64_t v =
                ( static_cast<std::uint64_t>( k.glyph ) << 32 ) |
                ( static_cast<std::uint64_t>( k.mode ) << 24 ) |
                ( static_cast<std::uint64_t>( k.disabled ) << 16 ) |
                static_cast<std::uint64_t>( k.height );
        return std::hash<std::uint64_t>{}( v );
    }
};

std::mutex                                                              s_vectorCacheMutex;
std::unordered_map<VectorCacheKey, wxBitmap, VectorCacheKeyHash>        s_bitmapCache;
std::unordered_map<VectorCacheKey, wxBitmapBundle, VectorCacheKeyHash>  s_bundleCache;

} // namespace


bool LixteenHasVectorIcon( BITMAPS aBitmap )
{
    return MapBitmapToGlyph( aBitmap ) != GlyphKind::None;
}


wxBitmap LixteenTryGetVectorBitmap( BITMAPS aBitmap, int aHeightPx, bool aDisabled )
{
    const GlyphKind glyph = MapBitmapToGlyph( aBitmap );
    if( glyph == GlyphKind::None )
        return wxNullBitmap;

    const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
    const int                h    = ( aHeightPx > 0 ) ? std::clamp( aHeightPx, 12, 64 ) : 16;

    const VectorCacheKey key{
        static_cast<std::uint16_t>( glyph ),
        static_cast<std::uint8_t>( std::clamp( static_cast<int>( mode ), 0, 2 ) ),
        static_cast<std::uint8_t>( aDisabled ? 1 : 0 ),
        static_cast<std::uint16_t>( h )
    };

    {
        std::lock_guard<std::mutex> lock( s_vectorCacheMutex );
        if( auto it = s_bitmapCache.find( key ); it != s_bitmapCache.end() )
            return it->second;
    }

    wxBitmap rendered = RenderSupersampledGlyphBitmap( glyph, mode, h, aDisabled );
    if( !rendered.IsOk() )
        return wxNullBitmap;

    std::lock_guard<std::mutex> lock( s_vectorCacheMutex );
    return s_bitmapCache.emplace( key, rendered ).first->second;
}


wxBitmapBundle LixteenTryGetVectorIconBundle( BITMAPS aBitmap, int aTargetHeight, bool aDisabled )
{
    const GlyphKind glyph = MapBitmapToGlyph( aBitmap );
    if( glyph == GlyphKind::None )
        return wxBitmapBundle();

    const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
    const int                baseH = ( aTargetHeight > 0 ) ? std::clamp( aTargetHeight, 12, 48 ) : 16;

    const VectorCacheKey key{
        static_cast<std::uint16_t>( glyph ),
        static_cast<std::uint8_t>( std::clamp( static_cast<int>( mode ), 0, 2 ) ),
        static_cast<std::uint8_t>( aDisabled ? 1 : 0 ),
        static_cast<std::uint16_t>( baseH )
    };

    {
        std::lock_guard<std::mutex> lock( s_vectorCacheMutex );
        if( auto it = s_bundleCache.find( key ); it != s_bundleCache.end() )
            return it->second;
    }

    wxVector<wxBitmap> variants;
    const int          h1 = baseH;
    const int          h2 = std::min( 64, ( baseH * 3 ) / 2 ); // 1.5x (24px for 16 DIP)
    const int          h3 = std::min( 64, baseH * 2 );         // 2.0x (32px for 16 DIP)

    wxBitmap b1 = RenderSupersampledGlyphBitmap( glyph, mode, h1, aDisabled );
    if( b1.IsOk() )
        variants.push_back( b1 );

    if( h2 != h1 )
    {
        wxBitmap b2 = RenderSupersampledGlyphBitmap( glyph, mode, h2, aDisabled );
        if( b2.IsOk() )
            variants.push_back( b2 );
    }

    if( h3 != h2 && h3 != h1 )
    {
        wxBitmap b3 = RenderSupersampledGlyphBitmap( glyph, mode, h3, aDisabled );
        if( b3.IsOk() )
            variants.push_back( b3 );
    }

    if( variants.empty() )
        return wxBitmapBundle();

    wxBitmapBundle bundle = wxBitmapBundle::FromBitmaps( variants );

    std::lock_guard<std::mutex> lock( s_vectorCacheMutex );
    return s_bundleCache.emplace( key, bundle ).first->second;
}


void LixteenClearVectorIconCache()
{
    std::lock_guard<std::mutex> lock( s_vectorCacheMutex );
    s_bitmapCache.clear();
    s_bundleCache.clear();
}
