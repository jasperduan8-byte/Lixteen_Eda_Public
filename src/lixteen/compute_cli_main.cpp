#include "lixteen/agent/agent_core.h"
#include "lixteen/agent/pcb_synthesis.h"
#include "lixteen/ai/ai_check_engine.h"
#include "lixteen/pcb/stackup_impedance.h"
#include "lixteen/sim/ngspice_runner.h"
#include "lixteen/sim/pi_solver.h"
#include "lixteen/sim/rf_fdtd_solver.h"
#include "lixteen/sim/si_solver.h"
#include "lixteen/sim/thermal_solver.h"
#include "lixteen/version.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>
#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace
{

using json = nlohmann::json;

json ReadStdinJson()
{
#if !defined(_WIN32)
    if (isatty(STDIN_FILENO))
    {
        return json::object();
    }
#endif
    std::ostringstream ss;
    ss << std::cin.rdbuf();
    const std::string raw = ss.str();
    if (raw.empty())
    {
        return json::object();
    }
    json parsed = json::parse(raw, nullptr, false);
    return parsed.is_discarded() ? json::object() : parsed;
}

int CmdInfo()
{
    using namespace lixteen::agent;
    AgentToolRegistry reg;
    RegisterCanonicalM51Tools(reg, [](std::string_view, std::string_view) -> AgentToolResult
    {
        return {false, "{}", ""};
    });

    json tools = json::array();
    for (const auto& t : reg.ListTools())
    {
        tools.push_back({
            {"name", t.name},
            {"mutates_design", t.mutates_design},
        });
    }

    const auto& presets = lixteen::pcb::BuiltInJlcpcbStackupPresets();
    json preset_ids = json::array();
    for (const auto& p : presets)
    {
        preset_ids.push_back({
            {"id", p.id},
            {"name", p.display_name},
            {"copper_layers", p.copper_layers},
            {"thickness_mm", p.nominal_thickness_mm},
        });
    }

    std::string ngspicePath;
    const bool ngspiceOk = lixteen::sim::IsNgspiceAvailable(&ngspicePath);

    json out = {
        {"ok", true},
        {"version", std::string(lixteen::kVersion)},
        {"canonical_mcp_tools_count", reg.ListTools().size()},
        {"canonical_mcp_tools", tools},
        {"stackup_presets_count", presets.size()},
        {"stackup_presets", preset_ids},
        {"ngspice_available", ngspiceOk},
        {"ngspice_library", ngspicePath},
#if defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
        {"libcurl_enabled", true},
#else
        {"libcurl_enabled", false},
#endif
        {"capabilities", {
            "impedance", "thermal", "rf_fdtd", "si", "pi",
            "ngspice", "autoroute", "mcp_tools", "selftest_posix",
        }},
    };
    std::cout << out.dump(2) << "\n";
    return 0;
}

int CmdImpedance(const json& req)
{
    using namespace lixteen::pcb;
    StackupSnapshot stackup;
    const std::string preset_id = req.value("preset_id", std::string("jlc_4l_jlc04161h_7628"));
    if (const auto* preset = FindJlcpcbPresetById(preset_id))
    {
        stackup = preset->stackup;
    }
    else
    {
        stackup.NormalizeDefaultIfEmpty(req.value("copper_layers", 4));
    }

    ImpedanceSynthesisRequest sreq;
    sreq.copper_layer_index = req.value("copper_layer_index", 0);
    sreq.is_differential    = req.value("is_differential", false);
    sreq.target_ohms        = req.value("target_ohms", sreq.is_differential ? 90.0 : 50.0);
    sreq.preferred_gap_mm   = req.value("preferred_gap_mm", 0.15);
    sreq.include_soldermask = req.value("include_soldermask", true);

    const auto sres = SynthesizeImpedanceGeometry(stackup, sreq);

    json out = {
        {"ok", sres.ok},
        {"preset_id", preset_id},
        {"target_ohms", sreq.target_ohms},
        {"is_differential", sreq.is_differential},
        {"width_mm", sres.width_mm},
        {"gap_mm", sres.gap_mm},
        {"achieved_ohms", sres.achieved_ohms},
        {"z0_single_ohms", sres.z0_single_ohms},
        {"effective_er", sres.effective_er},
        {"delay_ps_per_mm", sres.delay_ps_per_mm},
        {"model", sres.resolved_model_label},
        {"reference_layers", sres.reference_layers_label},
        {"note", sres.note},
    };
    std::cout << out.dump(2) << "\n";
    return sres.ok ? 0 : 1;
}

int CmdThermal(const json& req)
{
    using namespace lixteen::sim;
    SimBoardSnapshot board;
    board.project_name = req.value("project_name", std::string("colab_thermal_job"));
    board.min_x_mm     = 0.0;
    board.min_y_mm     = 0.0;
    board.max_x_mm     = req.value("board_w_mm", 60.0);
    board.max_y_mm     = req.value("board_h_mm", 40.0);
    board.stackup.NormalizeDefaultIfEmpty(req.value("copper_layers", 4));
    board.NormalizeStackupAndIndices();

    ThermalAnalysisRequest treq;
    treq.ambient_temp_c       = req.value("ambient_temp_c", 25.0);
    treq.h_conv_top_w_m2k     = req.value("h_conv_top_w_m2k", 10.0);
    treq.h_conv_bot_w_m2k     = req.value("h_conv_bot_w_m2k", 8.0);
    treq.grid_nx              = req.value("grid_nx", 28);
    treq.grid_ny              = req.value("grid_ny", 20);
    treq.run_transient        = req.value("run_transient", true);
    treq.transient_duration_s = req.value("transient_duration_s", 120.0);
    treq.transient_steps      = req.value("transient_steps", 12);

    if (req.contains("sources") && req["sources"].is_array() && !req["sources"].empty())
    {
        for (const auto& s : req["sources"])
        {
            ThermalPowerSourceSpec spec;
            spec.ref            = s.value("ref", std::string("U1"));
            spec.x_mm           = s.value("x_mm", board.max_x_mm * 0.5);
            spec.y_mm           = s.value("y_mm", board.max_y_mm * 0.5);
            spec.width_mm       = s.value("width_mm", 6.0);
            spec.height_mm      = s.value("height_mm", 6.0);
            spec.power_w        = s.value("power_w", 1.5);
            spec.r_theta_jb_c_w = s.value("r_theta_jb_c_w", 15.0);
            spec.tj_max_c       = s.value("tj_max_c", 125.0);
            treq.explicit_sources.push_back(std::move(spec));
        }
    }
    else
    {
        ThermalPowerSourceSpec def;
        def.ref       = "U1_MCU";
        def.x_mm      = board.max_x_mm * 0.5;
        def.y_mm      = board.max_y_mm * 0.5;
        def.width_mm  = 7.0;
        def.height_mm = 7.0;
        def.power_w   = req.value("power_w", 1.8);
        treq.explicit_sources.push_back(def);
    }

    const ThermalAnalysisResult tres = RunThermalAnalysis(board, treq);

    json comps = json::array();
    for (const auto& c : tres.component_reports)
    {
        comps.push_back({
            {"ref", c.ref},
            {"power_w", c.power_w},
            {"t_board_c", c.t_board_c},
            {"t_junction_c", c.t_junction_c},
            {"margin_c", c.margin_c},
            {"over_temp", c.over_temp},
        });
    }

    json out = {
        {"ok", tres.ok},
        {"solver_engine", tres.solver_engine},
        {"elapsed_ms", tres.elapsed_ms},
        {"error", tres.error},
        {"ambient_temp_c", tres.ambient_temp_c},
        {"total_power_w", tres.total_power_w},
        {"max_board_temp_c", tres.max_board_temp_c},
        {"avg_board_temp_c", tres.avg_board_temp_c},
        {"max_junction_temp_c", tres.max_junction_temp_c},
        {"fvm_nodes", tres.fvm_nodes},
        {"fvm_layers", tres.fvm_layers},
        {"solver_iterations", tres.solver_iterations},
        {"over_temp_count", tres.over_temp_count},
        {"component_reports", comps},
    };
    std::cout << out.dump(2) << "\n";
    return tres.ok ? 0 : 1;
}

int CmdRfFdtd(const json& req)
{
    using namespace lixteen::sim;
    SimBoardSnapshot board;
    board.project_name = req.value("project_name", std::string("colab_rf_job"));
    board.max_x_mm     = req.value("board_w_mm", 50.0);
    board.max_y_mm     = req.value("board_h_mm", 35.0);
    board.stackup.NormalizeDefaultIfEmpty(2);
    board.NormalizeStackupAndIndices();

    RfAntennaRequest rreq;
    const std::string topo = req.value("topology", std::string("ifa_24ghz"));
    if (topo == "meander_24ghz") rreq.topology = RfAntennaTopology::Meander24Ghz;
    else if (topo == "patch")    rreq.topology = RfAntennaTopology::MicrostripPatch;
    else if (topo == "dipole")   rreq.topology = RfAntennaTopology::HalfWaveDipole;
    else                         rreq.topology = RfAntennaTopology::Ifa24Ghz;

    rreq.center_freq_ghz   = req.value("center_freq_ghz", 2.45);
    rreq.f_min_ghz         = req.value("f_min_ghz", 1.80);
    rreq.f_max_ghz         = req.value("f_max_ghz", 3.20);
    rreq.num_freq_points   = req.value("num_freq_points", 41);
    rreq.fdtd_steps        = req.value("fdtd_steps", 360);
    rreq.cell_mm           = req.value("cell_mm", 2.0);
    rreq.antenna_length_mm = req.value("antenna_length_mm", 28.0);

    const RfAntennaResult rres = RunRfAntennaFdtd(board, rreq);

    json out = {
        {"ok", rres.ok},
        {"solver_engine", rres.solver_engine},
        {"elapsed_ms", rres.elapsed_ms},
        {"error", rres.error},
        {"grid", {rres.grid_nx, rres.grid_ny, rres.grid_nz}},
        {"time_steps", rres.time_steps},
        {"stable", rres.stable},
        {"resonant_freq_ghz", rres.resonant_freq_ghz},
        {"min_s11_db", rres.min_s11_db},
        {"min_vswr", rres.min_vswr},
        {"bw_10db_mhz", rres.bw_10db_mhz},
        {"peak_gain_dbi", rres.peak_gain_dbi},
        {"radiation_efficiency_pct", rres.radiation_efficiency_pct},
    };
    std::cout << out.dump(2) << "\n";
    return rres.ok ? 0 : 1;
}

int CmdSi(const json& req)
{
    using namespace lixteen::sim;
    SimBoardSnapshot board;
    board.project_name = req.value("project_name", std::string("colab_si_job"));
    board.max_x_mm     = req.value("board_w_mm", 80.0);
    board.max_y_mm     = req.value("board_h_mm", 50.0);
    board.stackup.NormalizeDefaultIfEmpty(req.value("copper_layers", 4));
    board.NormalizeStackupAndIndices();

    SiAnalysisRequest sreq;
    sreq.target_net        = req.value("target_net", std::string("DDR_DQ0"));
    sreq.partner_net       = req.value("partner_net", std::string());
    sreq.bit_rate_gbps     = req.value("bit_rate_gbps", 2.0);
    sreq.v_swing_v         = req.value("v_swing_v", 1.8);
    sreq.rise_time_ps      = req.value("rise_time_ps", 65.0);
    sreq.driver_z_ohm      = req.value("driver_z_ohm", 50.0);
    sreq.termination_z_ohm = req.value("termination_z_ohm", 50.0);
    sreq.rx_cap_pf         = req.value("rx_cap_pf", 1.2);
    sreq.prbs_bits         = req.value("prbs_bits", 20);

    if (req.contains("segments") && req["segments"].is_array() && !req["segments"].empty())
    {
        for (const auto& seg : req["segments"])
        {
            SiChannelSegment s;
            s.length_mm           = seg.value("length_mm", 25.0);
            s.width_mm            = seg.value("width_mm", 0.18);
            s.z0_ohm              = seg.value("z0_ohm", 50.0);
            s.eff_er              = seg.value("eff_er", 3.8);
            s.td_ps_per_mm        = seg.value("td_ps_per_mm", 6.5);
            s.loss_tangent        = seg.value("loss_tangent", 0.02);
            s.has_end_via         = seg.value("has_end_via", false);
            s.via_stub_mm         = seg.value("via_stub_mm", 0.0);
            s.crosses_plane_split = seg.value("crosses_plane_split", false);
            sreq.explicit_segments.push_back(std::move(s));
        }
    }
    else
    {
        SiChannelSegment seg1;
        seg1.length_mm   = req.value("length_mm", 45.0);
        seg1.z0_ohm      = req.value("z0_ohm", 50.0);
        seg1.has_end_via = req.value("has_via", true);
        seg1.via_stub_mm = req.value("via_stub_mm", 0.45);
        sreq.explicit_segments.push_back(seg1);

        SiChannelSegment seg2;
        seg2.length_mm = 20.0;
        seg2.z0_ohm    = req.value("z0_ohm", 50.0);
        sreq.explicit_segments.push_back(seg2);
    }

    const SiAnalysisResult res = RunSiAnalysis(board, sreq);

    json out = {
        {"ok", res.ok},
        {"solver_engine", res.solver_engine},
        {"elapsed_ms", res.elapsed_ms},
        {"error", res.error},
        {"net_name", res.net_name},
        {"total_length_mm", res.total_length_mm},
        {"total_delay_ps", res.total_delay_ps},
        {"nominal_z0_ohm", res.nominal_z0_ohm},
        {"tdr_z_min_ohm", res.tdr_z_min_ohm},
        {"tdr_z_max_ohm", res.tdr_z_max_ohm},
        {"eye_height_mv", res.eye_height_mv},
        {"eye_width_ps", res.eye_width_ps},
        {"eye_width_ui", res.eye_width_ui},
        {"jitter_pp_ps", res.jitter_pp_ps},
        {"bw_3db_ghz", res.bw_3db_ghz},
        {"s21_nyquist_db", res.s21_nyquist_db},
        {"worst_s11_inband_db", res.worst_s11_inband_db},
        {"discontinuity_count", res.discontinuities.size()},
    };
    std::cout << out.dump(2) << "\n";
    return res.ok ? 0 : 1;
}

int CmdPi(const json& req)
{
    using namespace lixteen::sim;
    SimBoardSnapshot board;
    board.project_name = req.value("project_name", std::string("colab_pi_job"));
    board.min_x_mm     = 0.0;
    board.min_y_mm     = 0.0;
    board.max_x_mm     = req.value("board_w_mm", 60.0);
    board.max_y_mm     = req.value("board_h_mm", 40.0);
    board.stackup.NormalizeDefaultIfEmpty(req.value("copper_layers", 4));
    board.NormalizeStackupAndIndices();

    // Provide a default power plane zone on In2.Cu if caller passes a parametric request
    SimZonePolygon pwrZone;
    pwrZone.uuid         = "z_pwr_0";
    pwrZone.net_name     = req.value("power_net", std::string("+3V3"));
    pwrZone.layer_name   = "In2.Cu";
    pwrZone.cu_layer_idx = (board.stackup.copper_layer_count >= 3) ? 2 : 0;
    pwrZone.is_filled    = true;
    pwrZone.min_x_mm     = 2.0;
    pwrZone.min_y_mm     = 2.0;
    pwrZone.max_x_mm     = board.max_x_mm - 2.0;
    pwrZone.max_y_mm     = board.max_y_mm - 2.0;
    board.zones.push_back(pwrZone);

    PiAnalysisRequest preq;
    preq.power_net         = pwrZone.net_name;
    preq.nominal_voltage_v = req.value("nominal_voltage_v", 3.3);
    preq.total_load_a      = req.value("total_load_a", 2.5);
    preq.board_temp_c      = req.value("board_temp_c", 55.0);
    preq.grid_nx           = req.value("grid_nx", 32);
    preq.grid_ny           = req.value("grid_ny", 24);

    if (req.contains("sinks") && req["sinks"].is_array() && !req["sinks"].empty())
    {
        for (const auto& s : req["sinks"])
        {
            PiLoadSinkSpec sink;
            sink.ref       = s.value("ref", std::string("U1"));
            sink.x_mm      = s.value("x_mm", board.max_x_mm * 0.7);
            sink.y_mm      = s.value("y_mm", board.max_y_mm * 0.5);
            sink.current_a = s.value("current_a", 1.0);
            preq.explicit_sinks.push_back(std::move(sink));
        }
    }
    else
    {
        PiLoadSinkSpec sink;
        sink.ref       = "U1_SOC";
        sink.x_mm      = board.max_x_mm * 0.75;
        sink.y_mm      = board.max_y_mm * 0.5;
        sink.current_a = preq.total_load_a;
        preq.explicit_sinks.push_back(sink);
    }

    PiDecapSpec c1;
    c1.ref = "C1_10uF"; c1.c_f = 10e-6; c1.esr_ohm = 0.008; c1.esl_h = 0.7e-9;
    PiDecapSpec c2;
    c2.ref = "C2_100nF"; c2.c_f = 100e-9; c2.esr_ohm = 0.020; c2.esl_h = 0.4e-9;
    preq.explicit_decaps = {c1, c2};

    const PiAnalysisResult res = RunPiAnalysis(board, preq);

    json out = {
        {"ok", res.ok},
        {"solver_engine", res.solver_engine},
        {"elapsed_ms", res.elapsed_ms},
        {"error", res.error},
        {"power_net", res.power_net},
        {"nominal_voltage_v", res.nominal_voltage_v},
        {"total_current_a", res.total_current_a},
        {"effective_dc_r_mohm", res.effective_dc_r_mohm},
        {"min_voltage_v", res.min_voltage_v},
        {"max_ir_drop_mv", res.max_ir_drop_mv},
        {"max_ir_drop_pct", res.max_ir_drop_pct},
        {"dcir_unknowns", res.dcir_unknowns},
        {"dcir_iterations", res.dcir_iterations},
        {"z_target_ohm", res.z_target_ohm},
        {"z_peak_ohm", res.z_peak_ohm},
        {"z_peak_freq_mhz", res.z_peak_freq_mhz},
        {"pdn_meets_target", res.pdn_meets_target},
        {"decap_count", res.decap_count},
    };
    std::cout << out.dump(2) << "\n";
    return res.ok ? 0 : 1;
}

int CmdNgspice(const json& req)
{
    using namespace lixteen::sim;
    const std::string defaultNetlist =
        "* Lixteen Colab RC Low-Pass Step Response\n"
        "V1 in 0 PULSE(0 3.3 0 1n 1n 50u 100u)\n"
        "R1 in out 1k\n"
        "C1 out 0 10n\n"
        ".end\n";

    const std::string netlist = req.value("netlist", defaultNetlist);
    std::vector<std::string> commands;
    if (req.contains("commands") && req["commands"].is_array())
    {
        for (const auto& c : req["commands"])
        {
            if (c.is_string()) commands.push_back(c.get<std::string>());
        }
    }
    if (commands.empty())
    {
        commands = {"tran 0.5u 50u"};
    }

    std::vector<std::string> vectors;
    if (req.contains("vectors") && req["vectors"].is_array())
    {
        for (const auto& v : req["vectors"])
        {
            if (v.is_string()) vectors.push_back(v.get<std::string>());
        }
    }
    if (vectors.empty())
    {
        vectors = {"time", "v(in)", "v(out)"};
    }

    const NgspiceRunResult res = RunNgspiceNetlist(netlist, commands, vectors);

    json vecSummary = json::object();
    for (const auto& [name, vd] : res.vectors)
    {
        const std::size_t n = vd.is_complex ? vd.complex_values.size() : vd.real_values.size();
        json sample = json::array();
        if (!vd.is_complex && !vd.real_values.empty())
        {
            const std::size_t step = std::max<std::size_t>(1, n / 10);
            for (std::size_t i = 0; i < n && sample.size() < 12; i += step)
            {
                sample.push_back(vd.real_values[i]);
            }
            if (n > 1) sample.push_back(vd.real_values.back());
        }
        vecSummary[name] = {
            {"count", n},
            {"is_complex", vd.is_complex},
            {"first", (!vd.is_complex && !vd.real_values.empty()) ? vd.real_values.front() : 0.0},
            {"last", (!vd.is_complex && !vd.real_values.empty()) ? vd.real_values.back() : 0.0},
            {"samples", sample},
        };
    }

    json out = {
        {"ok", res.ok},
        {"dll_path", res.dll_path},
        {"ngspice_version", res.ngspice_version},
        {"elapsed_ms", res.elapsed_ms},
        {"error", res.error},
        {"vectors", vecSummary},
    };
    std::cout << out.dump(2) << "\n";
    return res.ok ? 0 : 1;
}

int CmdAutoroute(const json& req)
{
    using namespace lixteen::agent;
    PcbOutlineSpec outline;
    outline.shape     = "rect";
    outline.x_mm      = req.value("origin_x_mm", 0.0);
    outline.y_mm      = req.value("origin_y_mm", 0.0);
    outline.width_mm  = req.value("board_w_mm", 40.0);
    outline.height_mm = req.value("board_h_mm", 30.0);

    std::vector<PcbRouterPadInput> pads;
    if (req.contains("pads") && req["pads"].is_array() && !req["pads"].empty())
    {
        for (const auto& p : req["pads"])
        {
            PcbRouterPadInput pad;
            pad.ref       = p.value("ref", std::string("U1"));
            pad.pad_number = p.value("pad", std::string("1"));
            pad.x_mm      = p.value("x_mm", 5.0);
            pad.y_mm      = p.value("y_mm", 5.0);
            pad.size_x_mm = p.value("size_x_mm", 0.8);
            pad.size_y_mm = p.value("size_y_mm", 0.8);
            pad.net_name  = p.value("net", std::string("NET1"));
            pad.copper_layers = {"F.Cu"};
            pads.push_back(std::move(pad));
        }
    }
    else
    {
        // Demo 3-net routing benchmark (SPI_CLK, SPI_MOSI, +3V3)
        auto addPad = [&](const char* ref, const char* num, double x, double y, const char* net)
        {
            PcbRouterPadInput p;
            p.ref = ref; p.pad_number = num; p.x_mm = x; p.y_mm = y;
            p.size_x_mm = 0.8; p.size_y_mm = 0.8; p.net_name = net;
            p.copper_layers = {"F.Cu"};
            pads.push_back(std::move(p));
        };
        addPad("U1", "1", 8.0, 10.0, "SPI_CLK");
        addPad("U2", "1", 30.0, 10.0, "SPI_CLK");
        addPad("U1", "2", 8.0, 13.0, "SPI_MOSI");
        addPad("U2", "2", 30.0, 16.0, "SPI_MOSI");
        addPad("U1", "3", 8.0, 18.0, "+3V3");
        addPad("U2", "3", 30.0, 12.0, "+3V3");
    }

    PcbAutorouteOptions opts;
    opts.grid_step_mm            = req.value("grid_step_mm", 0.25);
    opts.default_track_width_mm  = req.value("track_width_mm", 0.25);
    opts.default_clearance_mm    = req.value("clearance_mm", 0.20);
    opts.allow_vias              = req.value("allow_vias", true);
    opts.stackup.NormalizeDefaultIfEmpty(2);

    const PcbAutorouteResult res = AutoroutePcbNets(outline, pads, {}, {}, opts);

    json summaries = json::array();
    for (const auto& s : res.net_summaries)
    {
        summaries.push_back({
            {"net_name", s.net_name},
            {"routed", s.routed},
            {"track_count", s.track_count},
            {"via_count", s.via_count},
            {"length_mm", s.length_mm},
            {"note", s.note},
        });
    }

    json tracks = json::array();
    for (const auto& t : res.tracks)
    {
        tracks.push_back({
            {"x1_mm", t.x1_mm}, {"y1_mm", t.y1_mm},
            {"x2_mm", t.x2_mm}, {"y2_mm", t.y2_mm},
            {"width_mm", t.width_mm}, {"layer", t.layer}, {"net", t.net_name},
        });
    }

    json out = {
        {"ok", res.unrouted_nets == 0 && res.routed_nets > 0},
        {"total_nets", res.total_nets},
        {"routed_nets", res.routed_nets},
        {"unrouted_nets", res.unrouted_nets},
        {"track_segments", res.tracks.size()},
        {"via_count", res.vias.size()},
        {"corners_mitered", res.corners_mitered},
        {"net_summaries", summaries},
        {"tracks", tracks},
    };
    std::cout << out.dump(2) << "\n";
    return (res.routed_nets > 0) ? 0 : 1;
}

int CmdSelfTestPosix()
{
    using namespace lixteen::ai;
    SetCredentialTargetForTesting("selftest_posix_vault");
    const bool saved   = SaveApiKeyForProvider(AiProviderKind::GoogleGemini, "lx_test_key_12345", true);
    std::string loaded;
    const bool readOk  = LoadApiKeyForProvider(AiProviderKind::GoogleGemini, loaded, true) && loaded == "lx_test_key_12345";
    const bool disOk   = SetProviderApiKeyEnabled(AiProviderKind::GoogleGemini, false);
    std::string loadedDis;
    const bool blocked = !LoadApiKeyForProvider(AiProviderKind::GoogleGemini, loadedDis, true);
    const bool delOk   = DeleteApiKeyForProvider(AiProviderKind::GoogleGemini);
    ResetCredentialTarget();

    std::string ngPath;
    const bool ngOk = lixteen::sim::IsNgspiceAvailable(&ngPath);
#if defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
    const bool curlOk = true;
#else
    const bool curlOk = false;
#endif

    const bool allOk = saved && readOk && disOk && blocked && delOk && curlOk;
    json out = {
        {"ok", allOk},
        {"credential_store_roundtrip", saved && readOk && disOk && blocked && delOk},
        {"libcurl_enabled", curlOk},
        {"ngspice_available", ngOk},
        {"ngspice_library", ngPath},
    };
    std::cout << out.dump(2) << "\n";
    return allOk ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "Usage: lixteen-compute-cli <info|impedance|thermal|rf_fdtd|si|pi|ngspice|autoroute|selftest_posix>\n";
        return 2;
    }

    const std::string_view cmd(argv[1]);
    if (cmd == "info") return CmdInfo();
    if (cmd == "selftest_posix") return CmdSelfTestPosix();

    const json req = ReadStdinJson();
    if (cmd == "impedance") return CmdImpedance(req);
    if (cmd == "thermal")   return CmdThermal(req);
    if (cmd == "rf_fdtd")   return CmdRfFdtd(req);
    if (cmd == "si")        return CmdSi(req);
    if (cmd == "pi")        return CmdPi(req);
    if (cmd == "ngspice")   return CmdNgspice(req);
    if (cmd == "autoroute") return CmdAutoroute(req);

    std::cerr << "Unknown command: " << cmd << "\n";
    return 2;
}
