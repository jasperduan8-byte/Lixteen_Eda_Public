#include "agent/agent_internal.h"
#include "../ai/ai_internal.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::agent
{
using namespace lixteen::agent::agent_detail;
using lixteen::ai::detail::SafeJsonStr;

std::string SerializeSchMutationCommandJson(const SchMutationCommand& cmd)
{
    json wires = json::array();
    for (const auto& w : cmd.wires)
    {
        wires.push_back({
            {"x1_mm", w.x1_mm},
            {"y1_mm", w.y1_mm},
            {"x2_mm", w.x2_mm},
            {"y2_mm", w.y2_mm},
            {"net_name", w.net_name},
        });
    }
    json labels = json::array();
    for (const auto& l : cmd.labels)
    {
        labels.push_back({
            {"text", l.text},
            {"x_mm", l.x_mm},
            {"y_mm", l.y_mm},
            {"kind", l.kind},
            {"angle_deg", l.angle_deg},
            {"justify", l.justify},
        });
    }
    json junctions = json::array();
    for (const auto& jc : cmd.junctions)
    {
        junctions.push_back({{"x_mm", jc.x_mm}, {"y_mm", jc.y_mm}});
    }
    json no_connects = json::array();
    for (const auto& nc : cmd.no_connects)
    {
        no_connects.push_back({{"x_mm", nc.x_mm}, {"y_mm", nc.y_mm}});
    }
    json symbols = json::array();
    for (const auto& s : cmd.symbols)
    {
        symbols.push_back({
            {"lib_id", s.lib_id},
            {"ref", s.ref},
            {"value", s.value},
            {"footprint", s.footprint},
            {"x_mm", s.x_mm},
            {"y_mm", s.y_mm},
            {"angle_deg", s.angle_deg},
            {"mirror_x", s.mirror_x},
            {"mirror_y", s.mirror_y},
            {"unit", s.unit},
            {"is_power", s.is_power},
        });
    }
    json updates = json::array();
    for (const auto& u : cmd.updates)
    {
        updates.push_back({
            {"target_ref", u.target_ref},
            {"target_uuid", u.target_uuid},
            {"new_ref", u.new_ref},
            {"new_value", u.new_value},
            {"new_footprint", u.new_footprint},
            {"move_pos", u.move_pos},
            {"x_mm", u.x_mm},
            {"y_mm", u.y_mm},
            {"set_angle", u.set_angle},
            {"angle_deg", u.angle_deg},
        });
    }
    return json({
        {"action", cmd.action},
        {"wires", wires},
        {"labels", labels},
        {"junctions", junctions},
        {"no_connects", no_connects},
        {"symbols", symbols},
        {"updates", updates},
        {"delete_refs", cmd.delete_refs},
        {"delete_uuids", cmd.delete_uuids},
        {"undo_steps", cmd.undo_steps},
        {"commit_label", cmd.commit_label},
        {"output_path", cmd.output_path},
        {"image_width_px", cmd.image_width_px},
        {"image_height_px", cmd.image_height_px},
        {"target_sheet_name", cmd.target_sheet_name},
        {"target_sheet_file", cmd.target_sheet_file},
        {"sheet_x_mm", cmd.sheet_x_mm},
        {"sheet_y_mm", cmd.sheet_y_mm},
        {"sheet_w_mm", cmd.sheet_w_mm},
        {"sheet_h_mm", cmd.sheet_h_mm},
    }).dump();
}

bool ParseSchMutationCommandJson(std::string_view json_str, SchMutationCommand& out_cmd)
{
    json j = json::parse(json_str.begin(), json_str.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        return false;
    }
    out_cmd                   = SchMutationCommand{};
    out_cmd.action            = j.value("action", "");
    out_cmd.undo_steps        = std::max(1, j.value("undo_steps", 1));
    out_cmd.commit_label      = j.value("commit_label", "");
    out_cmd.output_path       = j.value("output_path", "");
    out_cmd.image_width_px    = j.value("image_width_px", 1600);
    out_cmd.image_height_px   = j.value("image_height_px", 1000);
    out_cmd.target_sheet_name = j.value("target_sheet_name", "");
    out_cmd.target_sheet_file = j.value("target_sheet_file", "");
    out_cmd.sheet_x_mm        = j.value("sheet_x_mm", 215.90);
    out_cmd.sheet_y_mm        = j.value("sheet_y_mm", 45.72);
    out_cmd.sheet_w_mm        = j.value("sheet_w_mm", 35.56);
    out_cmd.sheet_h_mm        = j.value("sheet_h_mm", 22.86);
    if (j.contains("wires") && j["wires"].is_array())
    {
        for (const auto& w : j["wires"])
        {
            if (!w.is_object()) continue;
            out_cmd.wires.push_back({
                w.value("x1_mm", 0.0),
                w.value("y1_mm", 0.0),
                w.value("x2_mm", 0.0),
                w.value("y2_mm", 0.0),
                w.value("net_name", ""),
            });
        }
    }
    if (j.contains("labels") && j["labels"].is_array())
    {
        for (const auto& l : j["labels"])
        {
            if (!l.is_object()) continue;
            out_cmd.labels.push_back({
                l.value("text", ""),
                l.value("x_mm", 0.0),
                l.value("y_mm", 0.0),
                l.value("kind", "local"),
                l.value("angle_deg", 0),
                l.value("justify", ""),
            });
        }
    }
    if (j.contains("junctions") && j["junctions"].is_array())
    {
        for (const auto& jc : j["junctions"])
        {
            if (!jc.is_object()) continue;
            out_cmd.junctions.push_back({jc.value("x_mm", 0.0), jc.value("y_mm", 0.0)});
        }
    }
    if (j.contains("no_connects") && j["no_connects"].is_array())
    {
        for (const auto& nc : j["no_connects"])
        {
            if (!nc.is_object()) continue;
            out_cmd.no_connects.push_back({nc.value("x_mm", 0.0), nc.value("y_mm", 0.0)});
        }
    }
    if (j.contains("symbols") && j["symbols"].is_array())
    {
        for (const auto& s : j["symbols"])
        {
            if (!s.is_object()) continue;
            out_cmd.symbols.push_back({
                s.value("lib_id", ""),
                s.value("ref", ""),
                s.value("value", ""),
                s.value("footprint", ""),
                s.value("x_mm", 0.0),
                s.value("y_mm", 0.0),
                s.value("angle_deg", 0),
                s.value("mirror_x", false),
                s.value("mirror_y", false),
                std::max(1, s.value("unit", 1)),
                s.value("is_power", false),
            });
        }
    }
    if (j.contains("updates") && j["updates"].is_array())
    {
        for (const auto& u : j["updates"])
        {
            if (!u.is_object()) continue;
            out_cmd.updates.push_back({
                u.value("target_ref", ""),
                u.value("target_uuid", ""),
                u.value("new_ref", ""),
                u.value("new_value", ""),
                u.value("new_footprint", ""),
                u.value("move_pos", false),
                u.value("x_mm", 0.0),
                u.value("y_mm", 0.0),
                u.value("set_angle", false),
                u.value("angle_deg", 0),
            });
        }
    }
    if (j.contains("delete_refs") && j["delete_refs"].is_array())
    {
        for (const auto& dr : j["delete_refs"])
        {
            if (dr.is_string()) out_cmd.delete_refs.push_back(dr.get<std::string>());
        }
    }
    if (j.contains("delete_uuids") && j["delete_uuids"].is_array())
    {
        for (const auto& du : j["delete_uuids"])
        {
            if (du.is_string()) out_cmd.delete_uuids.push_back(du.get<std::string>());
        }
    }
    return !out_cmd.action.empty();
}

std::string SerializePcbMutationCommandJson(const PcbMutationCommand& cmd)
{
    json tracks = json::array();
    for (const auto& t : cmd.tracks)
    {
        tracks.push_back({
            {"x1_mm", t.x1_mm},
            {"y1_mm", t.y1_mm},
            {"x2_mm", t.x2_mm},
            {"y2_mm", t.y2_mm},
            {"width_mm", t.width_mm},
            {"layer", t.layer},
            {"net_name", t.net_name},
        });
    }
    json vias = json::array();
    for (const auto& v : cmd.vias)
    {
        vias.push_back({
            {"x_mm", v.x_mm},
            {"y_mm", v.y_mm},
            {"diameter_mm", v.diameter_mm},
            {"drill_mm", v.drill_mm},
            {"top_layer", v.top_layer},
            {"bot_layer", v.bot_layer},
            {"net_name", v.net_name},
            {"via_type", v.via_type},
            {"backdrill_mode", v.backdrill_mode},
            {"top_backdrill_layer", v.top_backdrill_layer},
            {"bot_backdrill_layer", v.bot_backdrill_layer},
        });
    }
    json opoints = json::array();
    for (const auto& pt : cmd.outline_points)
    {
        opoints.push_back({{"x_mm", pt.x_mm}, {"y_mm", pt.y_mm}});
    }
    json mholes = json::array();
    for (const auto& mh : cmd.mounting_holes)
    {
        mholes.push_back({
            {"x_mm", mh.x_mm},
            {"y_mm", mh.y_mm},
            {"drill_mm", mh.drill_mm},
            {"pad_diameter_mm", mh.pad_diameter_mm},
            {"plated", mh.plated},
            {"ref", mh.ref},
        });
    }
    json nclasses = json::array();
    for (const auto& nc : cmd.design_rules.net_classes)
    {
        nclasses.push_back({
            {"name", nc.name},
            {"track_width_mm", nc.track_width_mm},
            {"clearance_mm", nc.clearance_mm},
            {"via_diameter_mm", nc.via_diameter_mm},
            {"via_drill_mm", nc.via_drill_mm},
            {"diff_pair_width_mm", nc.diff_pair_width_mm},
            {"diff_pair_gap_mm", nc.diff_pair_gap_mm},
            {"nets", nc.nets},
        });
    }
    json placements = json::array();
    for (const auto& pl : cmd.placements)
    {
        placements.push_back({
            {"ref", pl.ref},
            {"has_pos", pl.has_pos},
            {"x_mm", pl.x_mm},
            {"y_mm", pl.y_mm},
            {"has_angle", pl.has_angle},
            {"angle_deg", pl.angle_deg},
            {"layer", pl.layer},
        });
    }
    json zpoints = json::array();
    for (const auto& pt : cmd.zone.points)
    {
        zpoints.push_back({{"x_mm", pt.x_mm}, {"y_mm", pt.y_mm}});
    }

    json j = {
        {"action", cmd.action},
        {"tracks", tracks},
        {"vias", vias},
        {"has_outline_rect", cmd.has_outline_rect},
        {"undo_steps", cmd.undo_steps},
        {"commit_label", cmd.commit_label},
        {"delete_unused_footprints", cmd.delete_unused_footprints},
        {"update_footprint_links", cmd.update_footprint_links},
        {"replace_footprints", cmd.replace_footprints},
        {"has_outline_shape", cmd.has_outline_shape},
        {"outline_shape", cmd.outline_shape},
        {"outline_corner_radius_mm", cmd.outline_corner_radius_mm},
        {"outline_points", opoints},
        {"replace_existing_outline", cmd.replace_existing_outline},
        {"mounting_holes", mholes},
        {"design_rules", {
            {"apply_rules", cmd.design_rules.apply_rules},
            {"copper_layers", cmd.design_rules.copper_layers},
            {"board_thickness_mm", cmd.design_rules.board_thickness_mm},
            {"track_width_mm", cmd.design_rules.track_width_mm},
            {"clearance_mm", cmd.design_rules.clearance_mm},
            {"via_diameter_mm", cmd.design_rules.via_diameter_mm},
            {"via_drill_mm", cmd.design_rules.via_drill_mm},
            {"min_track_width_mm", cmd.design_rules.min_track_width_mm},
            {"min_via_diameter_mm", cmd.design_rules.min_via_diameter_mm},
            {"min_via_drill_mm", cmd.design_rules.min_via_drill_mm},
            {"copper_edge_clearance_mm", cmd.design_rules.copper_edge_clearance_mm},
            {"hole_clearance_mm", cmd.design_rules.hole_clearance_mm},
            {"hole_to_hole_mm", cmd.design_rules.hole_to_hole_mm},
            {"stackup_preset_id", cmd.design_rules.stackup_preset_id},
            {"copper_layer_names", cmd.design_rules.copper_layer_names},
            {"net_classes", nclasses},
            {"hdi_mode", cmd.design_rules.hdi_mode},
            {"allow_blind_buried_vias", cmd.design_rules.allow_blind_buried_vias},
            {"allow_microvias", cmd.design_rules.allow_microvias},
            {"min_microvia_diameter_mm", cmd.design_rules.min_microvia_diameter_mm},
            {"min_microvia_drill_mm", cmd.design_rules.min_microvia_drill_mm},
        }},
        {"placements", placements},
        {"adjust_silkscreen", cmd.adjust_silkscreen},
        {"ripup_nets", cmd.ripup_nets},
        {"ripup_all", cmd.ripup_all},
        {"include_vias", cmd.include_vias},
        {"include_zones", cmd.include_zones},
        {"zone", {
            {"op", cmd.zone.op},
            {"net_name", cmd.zone.net_name},
            {"layers", cmd.zone.layers},
            {"use_board_outline", cmd.zone.use_board_outline},
            {"edge_inset_mm", cmd.zone.edge_inset_mm},
            {"points", zpoints},
            {"clearance_mm", cmd.zone.clearance_mm},
            {"min_thickness_mm", cmd.zone.min_thickness_mm},
            {"pad_connection", cmd.zone.pad_connection},
            {"thermal_gap_mm", cmd.zone.thermal_gap_mm},
            {"thermal_bridge_mm", cmd.zone.thermal_bridge_mm},
            {"remove_islands", cmd.zone.remove_islands},
            {"priority", cmd.zone.priority},
        }},
        {"output_path", cmd.output_path},
        {"image_width_px", cmd.image_width_px},
        {"image_height_px", cmd.image_height_px},
    };
    if (cmd.has_outline_rect || cmd.has_outline_shape)
    {
        j["outline_rect"] = {
            {"x_mm", cmd.outline_rect.x_mm},
            {"y_mm", cmd.outline_rect.y_mm},
            {"width_mm", cmd.outline_rect.width_mm},
            {"height_mm", cmd.outline_rect.height_mm},
            {"stroke_mm", cmd.outline_rect.stroke_mm},
        };
    }
    return j.dump();
}

bool ParsePcbMutationCommandJson(std::string_view json_str, PcbMutationCommand& out_cmd)
{
    json j = json::parse(json_str.begin(), json_str.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        return false;
    }
    out_cmd                           = PcbMutationCommand{};
    out_cmd.action                    = j.value("action", "");
    out_cmd.has_outline_rect          = j.value("has_outline_rect", false);
    out_cmd.undo_steps                = std::max(1, j.value("undo_steps", 1));
    out_cmd.commit_label              = j.value("commit_label", "");
    out_cmd.delete_unused_footprints  = j.value("delete_unused_footprints", false);
    out_cmd.update_footprint_links    = j.value("update_footprint_links", true);
    out_cmd.replace_footprints        = j.value("replace_footprints", false);
    out_cmd.has_outline_shape         = j.value("has_outline_shape", false);
    out_cmd.outline_shape             = j.value("outline_shape", "rect");
    out_cmd.outline_corner_radius_mm  = j.value("outline_corner_radius_mm", 0.0);
    out_cmd.replace_existing_outline  = j.value("replace_existing_outline", true);
    out_cmd.adjust_silkscreen         = j.value("adjust_silkscreen", true);
    out_cmd.ripup_all                 = j.value("ripup_all", false);
    out_cmd.include_vias              = j.value("include_vias", true);
    out_cmd.include_zones             = j.value("include_zones", false);
    out_cmd.output_path               = j.value("output_path", "");
    out_cmd.image_width_px            = j.value("image_width_px", 1600);
    out_cmd.image_height_px           = j.value("image_height_px", 1000);

    if (j.contains("tracks") && j["tracks"].is_array())
    {
        for (const auto& t : j["tracks"])
        {
            if (!t.is_object()) continue;
            out_cmd.tracks.push_back({
                t.value("x1_mm", 0.0),
                t.value("y1_mm", 0.0),
                t.value("x2_mm", 0.0),
                t.value("y2_mm", 0.0),
                t.value("width_mm", 0.25),
                t.value("layer", "F.Cu"),
                t.value("net_name", ""),
            });
        }
    }
    if (j.contains("vias") && j["vias"].is_array())
    {
        for (const auto& v : j["vias"])
        {
            if (!v.is_object()) continue;
            out_cmd.vias.push_back({
                v.value("x_mm", 0.0),
                v.value("y_mm", 0.0),
                v.value("diameter_mm", 0.60),
                v.value("drill_mm", 0.30),
                v.value("top_layer", "F.Cu"),
                v.value("bot_layer", "B.Cu"),
                v.value("net_name", ""),
                v.value("via_type", "through"),
                v.value("backdrill_mode", "none"),
                v.value("top_backdrill_layer", ""),
                v.value("bot_backdrill_layer", ""),
            });
        }
    }
    if ((out_cmd.has_outline_rect || out_cmd.has_outline_shape) &&
        j.contains("outline_rect") && j["outline_rect"].is_object())
    {
        const json& r        = j["outline_rect"];
        out_cmd.outline_rect = {
            r.value("x_mm", 0.0),
            r.value("y_mm", 0.0),
            r.value("width_mm", 0.0),
            r.value("height_mm", 0.0),
            r.value("stroke_mm", 0.1),
        };
    }
    if (j.contains("outline_points") && j["outline_points"].is_array())
    {
        for (const auto& pt : j["outline_points"])
        {
            if (!pt.is_object()) continue;
            out_cmd.outline_points.push_back({pt.value("x_mm", 0.0), pt.value("y_mm", 0.0)});
        }
    }
    if (j.contains("mounting_holes") && j["mounting_holes"].is_array())
    {
        for (const auto& mh : j["mounting_holes"])
        {
            if (!mh.is_object()) continue;
            out_cmd.mounting_holes.push_back({
                mh.value("x_mm", 0.0),
                mh.value("y_mm", 0.0),
                mh.value("drill_mm", 2.7),
                mh.value("pad_diameter_mm", 0.0),
                mh.value("plated", false),
                mh.value("ref", ""),
            });
        }
    }
    if (j.contains("design_rules") && j["design_rules"].is_object())
    {
        const json& dr                       = j["design_rules"];
        auto& dst                            = out_cmd.design_rules;
        dst.apply_rules                      = dr.value("apply_rules", false);
        dst.copper_layers                    = dr.value("copper_layers", 2);
        dst.board_thickness_mm               = dr.value("board_thickness_mm", 1.6);
        dst.track_width_mm                   = dr.value("track_width_mm", 0.25);
        dst.clearance_mm                     = dr.value("clearance_mm", 0.20);
        dst.via_diameter_mm                  = dr.value("via_diameter_mm", 0.60);
        dst.via_drill_mm                     = dr.value("via_drill_mm", 0.30);
        dst.min_track_width_mm               = dr.value("min_track_width_mm", 0.15);
        dst.min_via_diameter_mm              = dr.value("min_via_diameter_mm", 0.45);
        dst.min_via_drill_mm                 = dr.value("min_via_drill_mm", 0.25);
        dst.copper_edge_clearance_mm         = dr.value("copper_edge_clearance_mm", 0.50);
        dst.hole_clearance_mm                = dr.value("hole_clearance_mm", 0.30);
        dst.hole_to_hole_mm                  = dr.value("hole_to_hole_mm", 0.30);
        dst.stackup_preset_id                = dr.value("stackup_preset_id", "");
        dst.hdi_mode                         = dr.value("hdi_mode", "none");
        dst.allow_blind_buried_vias          = dr.value("allow_blind_buried_vias", false);
        dst.allow_microvias                  = dr.value("allow_microvias", false);
        dst.min_microvia_diameter_mm         = dr.value("min_microvia_diameter_mm", 0.20);
        dst.min_microvia_drill_mm            = dr.value("min_microvia_drill_mm", 0.10);
        if (dr.contains("copper_layer_names") && dr["copper_layer_names"].is_array())
        {
            for (const auto& ln : dr["copper_layer_names"])
            {
                if (ln.is_string()) dst.copper_layer_names.push_back(ln.get<std::string>());
            }
        }
        if (dr.contains("net_classes") && dr["net_classes"].is_array())
        {
            for (const auto& nc : dr["net_classes"])
            {
                if (!nc.is_object()) continue;
                PcbNetClassCmdSpec spec;
                spec.name               = nc.value("name", "");
                spec.track_width_mm     = nc.value("track_width_mm", 0.25);
                spec.clearance_mm       = nc.value("clearance_mm", 0.20);
                spec.via_diameter_mm    = nc.value("via_diameter_mm", 0.60);
                spec.via_drill_mm       = nc.value("via_drill_mm", 0.30);
                spec.diff_pair_width_mm = nc.value("diff_pair_width_mm", 0.0);
                spec.diff_pair_gap_mm   = nc.value("diff_pair_gap_mm", 0.0);
                if (nc.contains("nets") && nc["nets"].is_array())
                {
                    for (const auto& nn : nc["nets"])
                    {
                        if (nn.is_string()) spec.nets.push_back(nn.get<std::string>());
                    }
                }
                dst.net_classes.push_back(std::move(spec));
            }
        }
    }
    if (j.contains("placements") && j["placements"].is_array())
    {
        for (const auto& pl : j["placements"])
        {
            if (!pl.is_object()) continue;
            out_cmd.placements.push_back({
                pl.value("ref", ""),
                pl.value("has_pos", true),
                pl.value("x_mm", 0.0),
                pl.value("y_mm", 0.0),
                pl.value("has_angle", false),
                pl.value("angle_deg", 0.0),
                pl.value("layer", ""),
            });
        }
    }
    if (j.contains("ripup_nets") && j["ripup_nets"].is_array())
    {
        for (const auto& rn : j["ripup_nets"])
        {
            if (rn.is_string()) out_cmd.ripup_nets.push_back(rn.get<std::string>());
        }
    }
    if (j.contains("zone") && j["zone"].is_object())
    {
        const json& z                = j["zone"];
        out_cmd.zone.op              = z.value("op", "add_and_fill");
        out_cmd.zone.net_name        = z.value("net_name", "GND");
        out_cmd.zone.use_board_outline = z.value("use_board_outline", true);
        out_cmd.zone.edge_inset_mm   = z.value("edge_inset_mm", 0.55);
        out_cmd.zone.clearance_mm    = z.value("clearance_mm", 0.25);
        out_cmd.zone.min_thickness_mm = z.value("min_thickness_mm", 0.20);
        out_cmd.zone.pad_connection  = z.value("pad_connection", "thermal");
        out_cmd.zone.thermal_gap_mm  = z.value("thermal_gap_mm", 0.25);
        out_cmd.zone.thermal_bridge_mm = z.value("thermal_bridge_mm", 0.35);
        out_cmd.zone.remove_islands  = z.value("remove_islands", "always");
        out_cmd.zone.priority        = z.value("priority", 0);
        if (z.contains("layers") && z["layers"].is_array())
        {
            out_cmd.zone.layers.clear();
            for (const auto& zl : z["layers"])
            {
                if (zl.is_string()) out_cmd.zone.layers.push_back(zl.get<std::string>());
            }
        }
        if (z.contains("points") && z["points"].is_array())
        {
            for (const auto& zp : z["points"])
            {
                if (!zp.is_object()) continue;
                out_cmd.zone.points.push_back({zp.value("x_mm", 0.0), zp.value("y_mm", 0.0)});
            }
        }
    }
    return !out_cmd.action.empty();
}

std::string SerializeEditorMutationReplyJson(const EditorMutationReply& reply)
{
    json ssyms = json::array();
    for (const auto& s : reply.sheet_symbols)
    {
        json pins = json::array();
        for (const auto& p : s.pins)
        {
            pins.push_back({
                {"number", p.number},
                {"name", p.name},
                {"elec_type", p.elec_type},
                {"x_mm", p.x_mm},
                {"y_mm", p.y_mm},
                {"out_dx", p.out_dx},
                {"out_dy", p.out_dy},
                {"net_name", p.net_name},
            });
        }
        ssyms.push_back({
            {"uuid", s.uuid},
            {"ref", s.ref},
            {"value", s.value},
            {"lib_id", s.lib_id},
            {"footprint", s.footprint},
            {"x_mm", s.x_mm},
            {"y_mm", s.y_mm},
            {"body_min_x_mm", s.body_min_x_mm},
            {"body_min_y_mm", s.body_min_y_mm},
            {"body_max_x_mm", s.body_max_x_mm},
            {"body_max_y_mm", s.body_max_y_mm},
            {"full_min_x_mm", s.full_min_x_mm},
            {"full_min_y_mm", s.full_min_y_mm},
            {"full_max_x_mm", s.full_max_x_mm},
            {"full_max_y_mm", s.full_max_y_mm},
            {"is_power", s.is_power},
            {"pins", pins},
        });
    }
    json swires = json::array();
    for (const auto& w : reply.sheet_wires)
    {
        swires.push_back({
            {"x1_mm", w.x1_mm}, {"y1_mm", w.y1_mm},
            {"x2_mm", w.x2_mm}, {"y2_mm", w.y2_mm},
            {"net_name", w.net_name},
        });
    }
    json sjunc = json::array();
    for (const auto& jc : reply.sheet_junctions)
    {
        sjunc.push_back({{"x_mm", jc.x_mm}, {"y_mm", jc.y_mm}});
    }
    json snc = json::array();
    for (const auto& nc : reply.sheet_no_connects)
    {
        snc.push_back({{"x_mm", nc.x_mm}, {"y_mm", nc.y_mm}});
    }
    json slbl = json::array();
    for (const auto& l : reply.sheet_labels)
    {
        slbl.push_back({{"text", l.text}, {"x_mm", l.x_mm}, {"y_mm", l.y_mm}, {"kind", l.kind}});
    }

    json pcb_fps = json::array();
    for (const auto& fp : reply.pcb_footprints)
    {
        json pads = json::array();
        for (const auto& pd : fp.pads)
        {
            pads.push_back({
                {"pad_number", pd.pad_number},
                {"world_x_mm", pd.world_x_mm},
                {"world_y_mm", pd.world_y_mm},
                {"local_x_mm", pd.local_x_mm},
                {"local_y_mm", pd.local_y_mm},
                {"size_x_mm", pd.size_x_mm},
                {"size_y_mm", pd.size_y_mm},
                {"drill_mm", pd.drill_mm},
                {"is_tht", pd.is_tht},
                {"is_npth", pd.is_npth},
                {"copper_layers", pd.copper_layers},
                {"net_name", pd.net_name},
            });
        }
        pcb_fps.push_back({
            {"uuid", fp.uuid},
            {"ref", fp.ref},
            {"fpid", fp.fpid},
            {"value", fp.value},
            {"x_mm", fp.x_mm},
            {"y_mm", fp.y_mm},
            {"angle_deg", fp.angle_deg},
            {"layer", fp.layer},
            {"locked", fp.locked},
            {"is_board_only", fp.is_board_only},
            {"local_crtyd_min_x_mm", fp.local_crtyd_min_x_mm},
            {"local_crtyd_min_y_mm", fp.local_crtyd_min_y_mm},
            {"local_crtyd_max_x_mm", fp.local_crtyd_max_x_mm},
            {"local_crtyd_max_y_mm", fp.local_crtyd_max_y_mm},
            {"pads", pads},
        });
    }
    json pcb_nrules = json::array();
    for (const auto& nr : reply.pcb_net_rules)
    {
        pcb_nrules.push_back({
            {"net_name", nr.net_name},
            {"track_width_mm", nr.track_width_mm},
            {"clearance_mm", nr.clearance_mm},
            {"via_diameter_mm", nr.via_diameter_mm},
            {"via_drill_mm", nr.via_drill_mm},
        });
    }
    json pcb_tracks = json::array();
    for (const auto& tr : reply.pcb_tracks)
    {
        pcb_tracks.push_back({
            {"x1_mm", tr.x1_mm}, {"y1_mm", tr.y1_mm},
            {"x2_mm", tr.x2_mm}, {"y2_mm", tr.y2_mm},
            {"width_mm", tr.width_mm}, {"layer", tr.layer},
            {"net_name", tr.net_name},
        });
    }
    json pcb_vias = json::array();
    for (const auto& vi : reply.pcb_vias)
    {
        pcb_vias.push_back({
            {"x_mm", vi.x_mm}, {"y_mm", vi.y_mm},
            {"diameter_mm", vi.diameter_mm}, {"drill_mm", vi.drill_mm},
            {"top_layer", vi.top_layer}, {"bot_layer", vi.bot_layer},
            {"net_name", vi.net_name},
            {"via_type", vi.via_type},
            {"backdrill_mode", vi.backdrill_mode},
            {"top_backdrill_layer", vi.top_backdrill_layer},
            {"bot_backdrill_layer", vi.bot_backdrill_layer},
        });
    }
    json pcb_zones = json::array();
    for (const auto& zn : reply.pcb_zones)
    {
        pcb_zones.push_back({
            {"uuid", zn.uuid},
            {"net_name", zn.net_name},
            {"layers", zn.layers},
            {"is_filled", zn.is_filled},
            {"outline_area_mm2", zn.outline_area_mm2},
            {"min_x_mm", zn.min_x_mm},
            {"min_y_mm", zn.min_y_mm},
            {"max_x_mm", zn.max_x_mm},
            {"max_y_mm", zn.max_y_mm},
        });
    }
    json op_pts = json::array();
    for (const auto& pt : reply.pcb_outline.points)
    {
        op_pts.push_back({{"x_mm", pt.x_mm}, {"y_mm", pt.y_mm}});
    }
    json op_holes = json::array();
    for (const auto& mh : reply.pcb_outline.mounting_holes)
    {
        op_holes.push_back({
            {"x_mm", mh.x_mm}, {"y_mm", mh.y_mm},
            {"drill_mm", mh.drill_mm}, {"pad_diameter_mm", mh.pad_diameter_mm},
            {"plated", mh.plated}, {"ref", mh.ref},
        });
    }

    return json({
        {"ok", reply.ok},
        {"error", reply.error},
        {"created_uuids", reply.created_uuids},
        {"undone_steps", reply.undone_steps},
        {"committed_steps", reply.committed_steps},
        {"undo_stack_depth", reply.undo_stack_depth},
        {"modified_count", reply.modified_count},
        {"deleted_count", reply.deleted_count},
        {"report_text", reply.report_text},
        {"sheet_symbols", ssyms},
        {"sheet_wires", swires},
        {"sheet_junctions", sjunc},
        {"sheet_no_connects", snc},
        {"sheet_labels", slbl},
        {"has_pcb_geometry", reply.has_pcb_geometry},
        {"pcb_outline", {
            {"has_outline", reply.pcb_outline.has_outline},
            {"shape", reply.pcb_outline.shape},
            {"x_mm", reply.pcb_outline.x_mm},
            {"y_mm", reply.pcb_outline.y_mm},
            {"width_mm", reply.pcb_outline.width_mm},
            {"height_mm", reply.pcb_outline.height_mm},
            {"corner_radius_mm", reply.pcb_outline.corner_radius_mm},
            {"points", op_pts},
            {"mounting_holes", op_holes},
        }},
        {"pcb_rules", {
            {"copper_layers", reply.pcb_rules.copper_layers},
            {"board_thickness_mm", reply.pcb_rules.board_thickness_mm},
            {"track_width_mm", reply.pcb_rules.track_width_mm},
            {"clearance_mm", reply.pcb_rules.clearance_mm},
            {"via_diameter_mm", reply.pcb_rules.via_diameter_mm},
            {"via_drill_mm", reply.pcb_rules.via_drill_mm},
            {"min_track_width_mm", reply.pcb_rules.min_track_width_mm},
            {"min_via_diameter_mm", reply.pcb_rules.min_via_diameter_mm},
            {"min_via_drill_mm", reply.pcb_rules.min_via_drill_mm},
            {"copper_edge_clearance_mm", reply.pcb_rules.copper_edge_clearance_mm},
            {"hole_clearance_mm", reply.pcb_rules.hole_clearance_mm},
            {"hole_to_hole_mm", reply.pcb_rules.hole_to_hole_mm},
            {"stackup_preset_id", reply.pcb_rules.stackup_preset_id},
            {"copper_layer_names", reply.pcb_rules.copper_layer_names},
            {"hdi_mode", reply.pcb_rules.hdi_mode},
            {"allow_blind_buried_vias", reply.pcb_rules.allow_blind_buried_vias},
            {"allow_microvias", reply.pcb_rules.allow_microvias},
            {"min_microvia_diameter_mm", reply.pcb_rules.min_microvia_diameter_mm},
            {"min_microvia_drill_mm", reply.pcb_rules.min_microvia_drill_mm},
        }},
        {"pcb_net_rules", pcb_nrules},
        {"pcb_footprints", pcb_fps},
        {"pcb_tracks", pcb_tracks},
        {"pcb_vias", pcb_vias},
        {"pcb_zones", pcb_zones},
        {"output_path", reply.output_path},
        {"image_width_px", reply.image_width_px},
        {"image_height_px", reply.image_height_px},
        {"file_size_bytes", reply.file_size_bytes},
    }).dump();
}

bool ParseEditorMutationReplyJson(std::string_view json_str, EditorMutationReply& out_reply)
{
    json j = json::parse(json_str.begin(), json_str.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        return false;
    }
    out_reply                  = EditorMutationReply{};
    out_reply.ok               = j.value("ok", false);
    out_reply.error            = j.value("error", "");
    out_reply.undone_steps     = j.value("undone_steps", 0);
    out_reply.committed_steps  = j.value("committed_steps", 0);
    out_reply.undo_stack_depth = j.value("undo_stack_depth", 0);
    out_reply.modified_count   = j.value("modified_count", 0);
    out_reply.deleted_count    = j.value("deleted_count", 0);
    out_reply.report_text      = j.value("report_text", "");
    out_reply.has_pcb_geometry = j.value("has_pcb_geometry", false);
    out_reply.output_path      = j.value("output_path", "");
    out_reply.image_width_px   = j.value("image_width_px", 0);
    out_reply.image_height_px  = j.value("image_height_px", 0);
    out_reply.file_size_bytes  = j.value("file_size_bytes", static_cast<std::size_t>(0));
    if (j.contains("created_uuids") && j["created_uuids"].is_array())
    {
        for (const auto& u : j["created_uuids"])
        {
            if (u.is_string()) out_reply.created_uuids.push_back(u.get<std::string>());
        }
    }
    if (j.contains("sheet_symbols") && j["sheet_symbols"].is_array())
    {
        for (const auto& s : j["sheet_symbols"])
        {
            if (!s.is_object()) continue;
            SchLiveSymbolInfo info;
            info.uuid          = s.value("uuid", "");
            info.ref           = s.value("ref", "");
            info.value         = s.value("value", "");
            info.lib_id        = s.value("lib_id", "");
            info.footprint     = s.value("footprint", "");
            info.x_mm          = s.value("x_mm", 0.0);
            info.y_mm          = s.value("y_mm", 0.0);
            info.body_min_x_mm = s.value("body_min_x_mm", 0.0);
            info.body_min_y_mm = s.value("body_min_y_mm", 0.0);
            info.body_max_x_mm = s.value("body_max_x_mm", 0.0);
            info.body_max_y_mm = s.value("body_max_y_mm", 0.0);
            info.full_min_x_mm = s.value("full_min_x_mm", 0.0);
            info.full_min_y_mm = s.value("full_min_y_mm", 0.0);
            info.full_max_x_mm = s.value("full_max_x_mm", 0.0);
            info.full_max_y_mm = s.value("full_max_y_mm", 0.0);
            info.is_power      = s.value("is_power", false);
            if (s.contains("pins") && s["pins"].is_array())
            {
                for (const auto& p : s["pins"])
                {
                    if (!p.is_object()) continue;
                    info.pins.push_back({
                        p.value("number", ""),
                        p.value("name", ""),
                        p.value("elec_type", ""),
                        p.value("x_mm", 0.0),
                        p.value("y_mm", 0.0),
                        p.value("out_dx", 0),
                        p.value("out_dy", 0),
                        p.value("net_name", ""),
                    });
                }
            }
            out_reply.sheet_symbols.push_back(std::move(info));
        }
    }
    if (j.contains("sheet_wires") && j["sheet_wires"].is_array())
    {
        for (const auto& w : j["sheet_wires"])
        {
            if (!w.is_object()) continue;
            out_reply.sheet_wires.push_back({
                w.value("x1_mm", 0.0), w.value("y1_mm", 0.0),
                w.value("x2_mm", 0.0), w.value("y2_mm", 0.0),
                w.value("net_name", ""),
            });
        }
    }
    if (j.contains("sheet_junctions") && j["sheet_junctions"].is_array())
    {
        for (const auto& jc : j["sheet_junctions"])
        {
            if (!jc.is_object()) continue;
            out_reply.sheet_junctions.push_back({jc.value("x_mm", 0.0), jc.value("y_mm", 0.0)});
        }
    }
    if (j.contains("sheet_no_connects") && j["sheet_no_connects"].is_array())
    {
        for (const auto& nc : j["sheet_no_connects"])
        {
            if (!nc.is_object()) continue;
            out_reply.sheet_no_connects.push_back({nc.value("x_mm", 0.0), nc.value("y_mm", 0.0)});
        }
    }
    if (j.contains("sheet_labels") && j["sheet_labels"].is_array())
    {
        for (const auto& l : j["sheet_labels"])
        {
            if (!l.is_object()) continue;
            out_reply.sheet_labels.push_back({
                l.value("text", ""), l.value("x_mm", 0.0), l.value("y_mm", 0.0), l.value("kind", "local")});
        }
    }
    if (j.contains("pcb_outline") && j["pcb_outline"].is_object())
    {
        const json& po                      = j["pcb_outline"];
        out_reply.pcb_outline.has_outline   = po.value("has_outline", false);
        out_reply.pcb_outline.shape         = po.value("shape", "rect");
        out_reply.pcb_outline.x_mm          = po.value("x_mm", 0.0);
        out_reply.pcb_outline.y_mm          = po.value("y_mm", 0.0);
        out_reply.pcb_outline.width_mm      = po.value("width_mm", 0.0);
        out_reply.pcb_outline.height_mm     = po.value("height_mm", 0.0);
        out_reply.pcb_outline.corner_radius_mm = po.value("corner_radius_mm", 0.0);
        if (po.contains("points") && po["points"].is_array())
        {
            for (const auto& pt : po["points"])
            {
                if (!pt.is_object()) continue;
                out_reply.pcb_outline.points.push_back({pt.value("x_mm", 0.0), pt.value("y_mm", 0.0)});
            }
        }
        if (po.contains("mounting_holes") && po["mounting_holes"].is_array())
        {
            for (const auto& mh : po["mounting_holes"])
            {
                if (!mh.is_object()) continue;
                out_reply.pcb_outline.mounting_holes.push_back({
                    mh.value("x_mm", 0.0), mh.value("y_mm", 0.0),
                    mh.value("drill_mm", 2.7), mh.value("pad_diameter_mm", 0.0),
                    mh.value("plated", false), mh.value("ref", ""),
                });
            }
        }
    }
    if (j.contains("pcb_rules") && j["pcb_rules"].is_object())
    {
        const json& pr                          = j["pcb_rules"];
        auto& dst                               = out_reply.pcb_rules;
        dst.copper_layers                       = pr.value("copper_layers", 2);
        dst.board_thickness_mm                  = pr.value("board_thickness_mm", 1.6);
        dst.track_width_mm                      = pr.value("track_width_mm", 0.25);
        dst.clearance_mm                        = pr.value("clearance_mm", 0.20);
        dst.via_diameter_mm                     = pr.value("via_diameter_mm", 0.60);
        dst.via_drill_mm                        = pr.value("via_drill_mm", 0.30);
        dst.min_track_width_mm                  = pr.value("min_track_width_mm", 0.15);
        dst.min_via_diameter_mm                 = pr.value("min_via_diameter_mm", 0.45);
        dst.min_via_drill_mm                    = pr.value("min_via_drill_mm", 0.25);
        dst.copper_edge_clearance_mm            = pr.value("copper_edge_clearance_mm", 0.50);
        dst.hole_clearance_mm                   = pr.value("hole_clearance_mm", 0.30);
        dst.hole_to_hole_mm                     = pr.value("hole_to_hole_mm", 0.30);
        dst.stackup_preset_id                   = pr.value("stackup_preset_id", "");
        dst.hdi_mode                            = pr.value("hdi_mode", "none");
        dst.allow_blind_buried_vias             = pr.value("allow_blind_buried_vias", false);
        dst.allow_microvias                     = pr.value("allow_microvias", false);
        dst.min_microvia_diameter_mm            = pr.value("min_microvia_diameter_mm", 0.20);
        dst.min_microvia_drill_mm               = pr.value("min_microvia_drill_mm", 0.10);
        if (pr.contains("copper_layer_names") && pr["copper_layer_names"].is_array())
        {
            for (const auto& ln : pr["copper_layer_names"])
            {
                if (ln.is_string()) dst.copper_layer_names.push_back(ln.get<std::string>());
            }
        }
    }
    if (j.contains("pcb_net_rules") && j["pcb_net_rules"].is_array())
    {
        for (const auto& nr : j["pcb_net_rules"])
        {
            if (!nr.is_object()) continue;
            out_reply.pcb_net_rules.push_back({
                nr.value("net_name", ""),
                nr.value("track_width_mm", 0.25),
                nr.value("clearance_mm", 0.20),
                nr.value("via_diameter_mm", 0.60),
                nr.value("via_drill_mm", 0.30),
            });
        }
    }
    if (j.contains("pcb_footprints") && j["pcb_footprints"].is_array())
    {
        for (const auto& fp : j["pcb_footprints"])
        {
            if (!fp.is_object()) continue;
            PcbLiveFootprintInfo info;
            info.uuid                 = fp.value("uuid", "");
            info.ref                  = fp.value("ref", "");
            info.fpid                 = fp.value("fpid", "");
            info.value                = fp.value("value", "");
            info.x_mm                 = fp.value("x_mm", 0.0);
            info.y_mm                 = fp.value("y_mm", 0.0);
            info.angle_deg            = fp.value("angle_deg", 0.0);
            info.layer                = fp.value("layer", "F.Cu");
            info.locked               = fp.value("locked", false);
            info.is_board_only        = fp.value("is_board_only", false);
            info.local_crtyd_min_x_mm = fp.value("local_crtyd_min_x_mm", 0.0);
            info.local_crtyd_min_y_mm = fp.value("local_crtyd_min_y_mm", 0.0);
            info.local_crtyd_max_x_mm = fp.value("local_crtyd_max_x_mm", 0.0);
            info.local_crtyd_max_y_mm = fp.value("local_crtyd_max_y_mm", 0.0);
            if (fp.contains("pads") && fp["pads"].is_array())
            {
                for (const auto& pd : fp["pads"])
                {
                    if (!pd.is_object()) continue;
                    PcbLivePadInfo pinfo;
                    pinfo.pad_number = pd.value("pad_number", "");
                    pinfo.world_x_mm = pd.value("world_x_mm", 0.0);
                    pinfo.world_y_mm = pd.value("world_y_mm", 0.0);
                    pinfo.local_x_mm = pd.value("local_x_mm", 0.0);
                    pinfo.local_y_mm = pd.value("local_y_mm", 0.0);
                    pinfo.size_x_mm  = pd.value("size_x_mm", 0.8);
                    pinfo.size_y_mm  = pd.value("size_y_mm", 0.8);
                    pinfo.drill_mm   = pd.value("drill_mm", 0.0);
                    pinfo.is_tht     = pd.value("is_tht", false);
                    pinfo.is_npth    = pd.value("is_npth", false);
                    pinfo.net_name   = pd.value("net_name", "");
                    if (pd.contains("copper_layers") && pd["copper_layers"].is_array())
                    {
                        for (const auto& cl : pd["copper_layers"])
                        {
                            if (cl.is_string()) pinfo.copper_layers.push_back(cl.get<std::string>());
                        }
                    }
                    info.pads.push_back(std::move(pinfo));
                }
            }
            out_reply.pcb_footprints.push_back(std::move(info));
        }
    }
    if (j.contains("pcb_tracks") && j["pcb_tracks"].is_array())
    {
        for (const auto& tr : j["pcb_tracks"])
        {
            if (!tr.is_object()) continue;
            out_reply.pcb_tracks.push_back({
                tr.value("x1_mm", 0.0), tr.value("y1_mm", 0.0),
                tr.value("x2_mm", 0.0), tr.value("y2_mm", 0.0),
                tr.value("width_mm", 0.25), tr.value("layer", "F.Cu"),
                tr.value("net_name", ""),
            });
        }
    }
    if (j.contains("pcb_vias") && j["pcb_vias"].is_array())
    {
        for (const auto& vi : j["pcb_vias"])
        {
            if (!vi.is_object()) continue;
            out_reply.pcb_vias.push_back({
                vi.value("x_mm", 0.0), vi.value("y_mm", 0.0),
                vi.value("diameter_mm", 0.60), vi.value("drill_mm", 0.30),
                vi.value("top_layer", "F.Cu"), vi.value("bot_layer", "B.Cu"),
                vi.value("net_name", ""),
                vi.value("via_type", "through"),
                vi.value("backdrill_mode", "none"),
                vi.value("top_backdrill_layer", ""),
                vi.value("bot_backdrill_layer", ""),
            });
        }
    }
    if (j.contains("pcb_zones") && j["pcb_zones"].is_array())
    {
        for (const auto& zn : j["pcb_zones"])
        {
            if (!zn.is_object()) continue;
            PcbLiveZoneInfo zinfo;
            zinfo.uuid             = zn.value("uuid", "");
            zinfo.net_name         = zn.value("net_name", "");
            zinfo.is_filled        = zn.value("is_filled", false);
            zinfo.outline_area_mm2 = zn.value("outline_area_mm2", 0.0);
            zinfo.min_x_mm         = zn.value("min_x_mm", 0.0);
            zinfo.min_y_mm         = zn.value("min_y_mm", 0.0);
            zinfo.max_x_mm         = zn.value("max_x_mm", 0.0);
            zinfo.max_y_mm         = zn.value("max_y_mm", 0.0);
            if (zn.contains("layers") && zn["layers"].is_array())
            {
                for (const auto& zl : zn["layers"])
                {
                    if (zl.is_string()) zinfo.layers.push_back(zl.get<std::string>());
                }
            }
            out_reply.pcb_zones.push_back(std::move(zinfo));
        }
    }
    return true;
}


}  // namespace lixteen::agent
