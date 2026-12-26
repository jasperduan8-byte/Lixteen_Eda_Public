#include "lixteen/agent/mcp_prompt_catalog.h"
#include "lixteen/ai/prompt_merge.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>

namespace lixteen::agent
{
namespace
{

using json = nlohmann::json;

using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

std::mutex& OverrideRootMutex()
{
    static std::mutex m;
    return m;
}

std::filesystem::path& OverrideRootStorage()
{
    static std::filesystem::path p;
    return p;
}

constexpr const char* kBuiltinManifestJson = R"json({
  "schema": "lixteen-mcp-prompt-pack/v1",
  "spec_id": "lixteen-eda-mcp-rules-and-skill",
  "version": "1.0.0",
  "updated_at": "2026-12-19",
  "description": "Lixteen EDA 外部 CLI（Antigravity / Codex）可热更新、分模块 MCP 规则与技能模板库。修改本目录或用户覆盖目录下的 .md / manifest.json 后，下次启动软件或点击「MCP → 同步配置」即自动热重载并同步，无需重新编译。",
  "override_hint": "用户可在 <UserSettings>/prompts/mcp/（或环境变量 LIXTEEN_MCP_PROMPTS_DIR）放置同名文件或新增参考模块，优先级高于软件内置资产目录，软件升级不会覆盖个人定制内容。",
  "rules": {
    "agy": [
      "rules/00_core_control_rules.md",
      "rules/10_intent_routing.md"
    ],
    "codex": [
      "rules/00_core_control_rules.md",
      "rules/10_intent_routing.md",
      "rules/20_codex_delta.md"
    ]
  },
  "skill": {
    "entry": "skill/SKILL.md",
    "references": [
      "skill/references/10_schematic_design_standards.md",
      "skill/references/20_library_and_footprint_guard.md",
      "skill/references/30_pcb_layout_and_routing.md",
      "skill/references/40_design_review_and_reference.md"
    ]
  }
}
)json";

constexpr const char* kBuiltinCoreControlRules =
R"(# Lixteen EDA 2.0 Live MCP Control Rule

- Whenever the user asks to inspect, review, draw, or modify schematics/PCBs while Lixteen EDA is running with the `lixteen-eda` MCP server connected:
  1. **Control Lixteen EDA directly via `# lixteen-eda` MCP tools.** Never suggest installing other CAD Marketplace plugins (such as `CAD and Simulation`), and never write Python/Shell scripts or parse raw `.kicad_sch`/`.kicad_pcb` files when in-memory MCP tools provide live access.
  2. **Atomic undo safety (`Ctrl+Z`)**: Always bracket every schematic or PCB edit sequence with `agent_begin_batch` -> edit tools (`lib_*` / `sch_*` / `pcb_*`) -> `agent_commit_batch`.
  3. **Zero hallucination & package integrity**: Never fabricate component parameters, pinouts, footprint package types (never substitute QFN/DFN for BGA/CSP), net connections, applied edits, or passing ERC/DRC results.
  4. **Consult modular engineering playbooks on demand**: Before drawing schematics, generating/assigning footprints, laying out/routing PCBs, or running full audits, load only the matching playbook in `lixteen-eda` skill `references/`.
)";

constexpr const char* kBuiltinIntentRouting =
R"(## Intent Routing (Do NOT Force Full-Board Review on Every Turn)

- **Edit / Draw / Modify requests**:
  - Do **NOT** run a full-board review or dump all nets first.
  - Query only the minimal target context when needed (`project_get_state` or targeted `query_component_details(refs=[...])`), then directly execute `agent_begin_batch` -> needed edit tools (`sch_synthesize_module`, `sch_place_components`, `sch_connect_pins`, `sch_attach_power_and_flags`, `sch_modify_or_delete_items`, `sch_add_wires_and_labels`, `lib_search_symbols`, `lib_search_footprints`, `lib_generate_symbol_and_footprint`, `pcb_sync_from_schematic`, `pcb_set_board_outline`, `pcb_configure_design_rules`, `pcb_place_footprints`, `pcb_autoroute_nets`, `pcb_manage_copper_zones`, `pcb_add_tracks_and_graphics`, `design_review_and_autofix`) -> `agent_commit_batch` -> targeted `verify_run_erc_drc_summary` for the modified domain only.
- **Pure Q&A / Concept questions**:
  - Answer directly without querying project nets unless the user specifically asks about the active open design.
- **Explicit Design Review / Audit requests only**:
  - Follow progressive read-only inspection (`get_design_overview`, `query_similar_nets_and_parity`, targeted `query_net_topology`, `query_component_details`, `query_pcb_layout_and_dfm` only when PCB is in scope, `verify_run_erc_drc_summary`).
  - When reviewing schematics only OR when PCB is unstarted/unrouted (`design_stage: schematic_only | pcb_unrouted`), inspect only schematics with `scope="schematic"` (`run_erc=true, run_drc=false`).
)";

constexpr const char* kBuiltinCodexDelta =
R"(## Codex CLI Modular Playbook Location

- Detailed Lixteen EDA engineering playbooks synced alongside this rule block live under `~/.codex/lixteen-eda/`:
  - Entry workflow: `~/.codex/lixteen-eda/SKILL.md`
  - Schematic drafting standards: `~/.codex/lixteen-eda/references/10_schematic_design_standards.md`
  - Symbol & footprint safety guard: `~/.codex/lixteen-eda/references/20_library_and_footprint_guard.md`
  - PCB layout & routing standards: `~/.codex/lixteen-eda/references/30_pcb_layout_and_routing.md`
  - Design review & OEM datasheet audit: `~/.codex/lixteen-eda/references/40_design_review_and_reference.md`
- Read only the single matching reference playbook needed for the current task; do not bulk-load unrelated playbooks on simple Q&A turns.
)";

constexpr const char* kBuiltinSkillEntry =
R"(---
name: lixteen-eda
description: Inspect and directly modify live Lixteen EDA 2.0 schematics and PCBs over the local lixteen-eda MCP Named Pipe, backed by modular hardware engineering playbooks.
---

# Lixteen EDA 2.0 Live MCP Workflow

Choose the matching workflow based on user intent — never dump all nets or run a full review when the user only asks for a direct edit or quick hardware Q&A.

## A. Direct Edit / Draw / Layout / Routing Workflow
1. **Minimal context only**: If target coordinates/pins are unknown, query only `project_get_state` or targeted `query_component_details(refs=[...])` — do **NOT** scan all nets.
2. **Load only the matching playbook** from `references/` below when drafting schematics, creating/changing footprints, or placing/routing PCBs.
3. **Atomic canvas edit**: Start with `agent_begin_batch`, directly invoke the needed `lib_*` / `sch_*` / `pcb_*` tools (`sch_synthesize_module`, `sch_place_components`, `sch_connect_pins`, `sch_attach_power_and_flags`, `sch_modify_or_delete_items`, `sch_add_wires_and_labels`, `lib_search_symbols`, `lib_search_footprints`, `lib_generate_symbol_and_footprint`, `pcb_sync_from_schematic`, `pcb_set_board_outline`, `pcb_configure_design_rules`, `pcb_place_footprints`, `pcb_autoroute_nets`, `pcb_manage_copper_zones`, `pcb_add_tracks_and_graphics`, `design_review_and_autofix`), and finish with `agent_commit_batch`.
4. **Targeted verification**: Run `verify_run_erc_drc_summary` only for the modified domain (`schematic` or `pcb`) and report the exact applied changes.

## B. Explicit Design Review / Audit Workflow (Review Requests Only)
1. Read `references/40_design_review_and_reference.md`.
2. Read live overview via `get_design_overview` and parity/package anomalies via `query_similar_nets_and_parity`.
3. Inspect relevant nets/parts with targeted `query_net_topology`, `query_component_details`, `query_pcb_layout_and_dfm` (only when PCB is in scope), `read_reference_material`, and `compute_hardware_formula`.
4. Run `verify_run_erc_drc_summary` matching the requested scope (`schematic`, `pcb`, or `all`).

## C. Modular Engineering Playbooks (`references/`)

Read **only** the reference module(s) relevant to the current engineering task:

| Task Type | Reference Playbook | Core Focus |
| :--- | :--- | :--- |
| Drawing / editing schematics | `references/10_schematic_design_standards.md` | Wire stub clearance, zero overlapping net labels/GND symbols, multi-sheet zoning + Version / Block Diagram / Power Topology sheets |
| Generating / assigning symbols & footprints | `references/20_library_and_footprint_guard.md` | Strict Datasheet package check, zero BGA-to-QFN mistakes, pin count / Pin1 / polarity / EPAD verification |
| PCB placement, zoning & routing | `references/30_pcb_layout_and_routing.md` | Mechanical/connector lock, functional zoning, power hot-loop & decoupling pad proximity, differential/return-via rules, DFM |
| Full schematic/PCB review & OEM audit | `references/40_design_review_and_reference.md` | Progressive read-only audit, formula checks, reference folder & OEM datasheet cross-check, severity grading |
)";

constexpr const char* kBuiltinRef10Schematic =
R"(# Module 10: Schematic Drafting & Human-Readability Standards

Schematics must be clean and immediately legible to human hardware engineers — never produce cramped "net-label soup" that only a parser can read.

## 1. Wire Stub Clearance & Zero Overlapping Labels
- **Extend pin stubs before attaching labels or power symbols**: Draw an orthogonal wire stub of at least `2.54 mm–5.08 mm` (100–200 mil; longer when bus labels are wide) out from IC/component pins before attaching net labels, global labels, or `GND`/`VCC` power symbols.
- **Zero visual overlap**:
  - Never place `GND` / power symbols on top of net labels, wire segments, pin numbers, or component bodies.
  - Keep vertical spacing between adjacent horizontal bus labels wide enough so label text never collides (stagger or lengthen stubs when pin pitch is dense).
  - Place reference designators (`R*`, `C*`, `U*`) and values (`10k`, `100nF/16V`) outside wires and pin zones.
- **Signal & power flow**: Follow left-to-right signal flow (inputs on left, outputs on right) and top-to-bottom power flow (higher voltage rails on top, `GND` pointing downward). Use orthogonal wires and explicit junctions; avoid unnecessary wire crossings.

## 2. Multi-Sheet Architecture & Mandatory Overview Sheets (Complex Designs)
- **Partition by functional subsystem**: When a board exceeds a single simple circuit block (e.g., SoC/MCU + multi-rail power + interfaces + drivers), split schematics cleanly into dedicated functional sheets (Power, MCU/SoC, Memory/Storage, USB/Comms, Power Stage/Drivers, Connectors) instead of dumping every component onto one overcrowded page.
- **Three standard overview sheets for multi-page projects**:
  1. **Version & Revision History (`版本管理`)**: Document revision table (`Rev`, `Date`, `Author`, `Change Summary`), project metadata, and sheet directory index.
  2. **System Architecture Block Diagram (`系统架构图`)**: High-level functional blocks, bus/interface arrows (`USB`, `I2C`, `SPI`, `UART`, `CAN`, `MIPI`, `ETH`), voltage domains, and key clock sources.
  3. **Power Topology / Power Tree (`电源拓扑图`)**: Input source -> protection -> Buck/Boost/PMIC -> LDO -> load domains, annotated with nominal voltage, max current, power sequence (`EN`/`PG`), and rail names matching the schematic nets.

## 3. Baseline Electrical Completeness
- Attach `PWR_FLAG` to passive power entry rails (connectors/fuses/beads) where needed for clean ERC.
- USB Type-C Sink: connect `CC1` and `CC2` to **two separate `5.1kΩ` resistors** to `GND` (never tie `CC1` and `CC2` together onto one resistor).
- Place local `100nF` decoupling on every IC supply group and bulk storage capacitance on power stages.
- Mark unpopulated parts explicitly as `DNP`, include key parameters (voltage rating / tolerance / MPN where known), and add `TP` test points on main power rails, `SW`, `FB`, `NRST`, and debug buses.
)";

constexpr const char* kBuiltinRef20Library =
R"(# Module 20: Symbol & Footprint Library Safety Guard

Package errors (such as turning a BGA SoC into a QFN) cause immediate board scrap. Enforce these hard gates before creating, modifying, or binding any symbol or footprint.

## 1. Datasheet-First Package Verification (Hard Redline)
- **Never guess physical package type from pin count alone.** Before calling `lib_generate_symbol_and_footprint` or assigning a `Footprint` property, verify the exact package family, body dimensions, pin pitch, and pad layout from:
  1. User-supplied reference folders / OEM Datasheets (`read_reference_material`),
  2. Existing verified Lixteen / KiCad standard libraries (`lib_search_symbols`, `lib_search_footprints`), or
  3. Online OEM datasheet lookup when enabled (`web_search_datasheet`).
- **Zero BGA / CSP -> QFN / DFN substitution**:
  - If the chip datasheet specifies `BGA`, `FBGA`, `TFBGA`, `LFBGA`, `VFBGA`, `WLCSP`, or `CSP`, or if schematic pin numbers use grid coordinates (`A1`, `B2`, `AA12`, etc.), you **MUST** use or build a true ball-grid array footprint matching the exact ball map and pitch.
  - **NEVER** map a BGA/CSP part to `QFN`, `DFN`, `LQFP`, `SOP`, or a footprint with a giant abnormal center ground pad (e.g., `145 GND` / `81 GND` QFN-style pads).
- **Connectors & multi-row headers**: Verify exact row count, pitch (`0.4 mm` / `0.5 mm` BTB vs `1.27 mm` / `2.54 mm` header), pin numbering order (zig-zag vs sequential U-order), and mating-board mirror orientation.

## 2. Pin Count, Pin 1, Polarity & Thermal Pad (`EPAD`) Parity
- **1-to-1 electrical pin <-> footprint pad check**: Ensure every schematic pin number exists on the assigned footprint (no orphaned pins, no unmapped pads unless explicitly mechanical shield/mounting pads).
- **Discrete polarity & pinout**:
  - Verify `P-MOS` / `N-MOS` `G/D/S` pin numbers and body diode orientation (especially for reverse-polarity protection and load switches).
  - Verify BJT `E/B/C`, diode/LED `A/K`, TVS, and polarized capacitor `+/-` pad numbering matches the chosen package (`SOT-23`, `SOD-123`, `SMA/SMB`, etc.).
- **Thermal pad (`EPAD`) electrical net**: Confirm from the datasheet whether `EPAD` connects to `GND`, `PGND`, `VEE`/`SW`, or must remain floating/isolated — never blindly short `EPAD` to `GND`.

## 3. Honest Escalation When Datasheet Is Missing
- If exact mechanical dimensions or pinout cannot be confirmed from libraries or datasheets, stop and explicitly report the missing package spec to the user instead of fabricating an unverified footprint.
)";

constexpr const char* kBuiltinRef30Pcb =
R"(# Module 30: PCB Layout, Zoning & Routing Engineering Standards

Never place components randomly or route blindly. Follow structured mechanical lock, functional zoning, power/signal integrity, and DFM rules.

## 1. Mechanical Lock & Functional Zoning (Placement Order)
1. **Board outline & mechanical constraints first**: Define `Edge.Cuts`, mounting holes (`MountingHole` screw-head clearance keepouts), height-limit / keepout zones, and fixed board-edge connectors.
2. **Connector orientation**: Place edge connectors (USB-C, JST, screw terminals, SD slot, pin headers) flush to the board edge with the **mating opening facing outward** and **solder pads facing inward**. Leave physical plug/housing clearance between neighboring connectors.
3. **Partition by function & signal flow**: Group and separate:
   - Input protection (`Fuse`/`TVS`/`ESD`) immediately behind connectors,
   - Switching power stages (Buck/Boost/PMIC) away from sensitive analog/RF/crystal sections,
   - Core MCU/SoC centrally located to minimize fanout distance,
   - High-current drivers / thermal loads near airflow or copper dissipation areas.
4. **Zero overlaps or out-of-bounds**: Verify zero courtyard/pad collisions, zero edge violations, and keep large MLCCs / crystals away from V-Cut/depaneling stress edges.

## 2. Decoupling, Switching Loops & Kelvin Sensing
- **Decoupling pad proximity**: Place local `100nF` caps as close as physically possible to each IC supply pin (target pad-to-pad distance `<= 2.5–3.0 mm`, flag if `> 4.0 mm`), with the **supply pad closer to the IC VDD pin than the GND pad** (never reversed polarity). Distribute caps across all VDD pin sides rather than clustering in one corner.
- **Tight DC-DC hot loop**: Keep `Cin -> Power IC/MOS -> L -> Cout` compact on the same layer to minimize `di/dt` EMI.
- **FB Kelvin & SW discipline**: Keep feedback resistors `R_top`/`R_bottom` tight to the `FB` pin (`< 4 mm`); route `FB` away from `SW` and never under the inductor; keep `SW` copper compact (just enough for current/thermal, never a giant radiating antenna); place `C_BST` tight to `BST/SW`.

## 3. Clocks, High-Speed Differential Pairs & Return Paths
- **Crystals**: Place `< 6–8 mm` from MCU clock pins with load caps tight beside the crystal, intact reference ground directly beneath, no noisy/switching traces crossing underneath, and optional guard ring.
- **Differential pairs** (`USB DP/DM`, `MIPI`, `ETH`, `CAN`): Route tightly coupled with matched lengths (USB `< 1–2 mm`, high-speed `< 0.5 mm`) and symmetric layer-change vias.
- **Reference plane continuity**:
  - **4+ layer boards**: Keep continuous GND plane under high-speed traces; never cross plane splits; place adjacent **GND return vias** whenever signals change reference layers.
  - **2-layer boards**: Avoid long orthogonal traces on the bottom layer that slice the GND pour into isolated islands; stitch GND regions with vias.

## 4. Current Capacity, ESD Path & DFM
- **Trace width & multi-via arrays**: Size power traces/polygons for real current and temperature rise; a standard `0.3 mm` drill via safely carries ~`1–1.5 A` steady state — always parallel multiple vias on high-current rails and thermal pads.
- **Inline ESD/TVS flow**: Place ESD/TVS `< 8–10 mm` from the connector in strict **`Connector Pad -> TVS/ESD Pad -> Protected IC`** series order (avoid long stubs).
- **DFM sanity**: Fill all copper zones (`unfilled_zone_count == 0`), prevent `0402/0603` tombstoning (use thermal reliefs on pads touching large pours), avoid un-plugged via-in-pad on standard SMD pads, and keep silkscreen/Pin1 markers legible off pads.
)";

constexpr const char* kBuiltinRef40Review =
R"(# Module 40: Design Review & OEM Reference Audit Standards

Run this workflow **only** when the user explicitly requests a design review, audit, error check, or DFM/ERC/DRC inspection.

## 1. Progressive Read-Only Evidence Collection
1. **Scope lock**:
   - Schematic-only review OR PCB unstarted/unrouted (`design_stage: schematic_only | pcb_unrouted`): inspect schematics only; do **NOT** call `query_pcb_layout_and_dfm`; run `verify_run_erc_drc_summary(scope="schematic", run_erc=true, run_drc=false)`.
   - PCB-only or full-project review: include PCB layout/DFM & cross-domain parity checks.
2. **Systematic passes (use `offset`/`limit` pagination on large boards)**:
   - `get_design_overview` -> baseline ERC/DRC/import diagnostics, sheet loads, power rails, layer rules.
   - `query_similar_nets_and_parity` -> split-net typos, `single_node_nets`, `dangling_pins`, I2C pull-ups, `sch_pcb_parity`, and **`footprint_anomalies`** (catch BGA-as-QFN immediately).
   - Targeted `query_net_topology` & `query_component_details` -> trace power trees, core ICs (`U*`), connectors (`J*`), MOSFETs/diodes (`Q*`/`D*`), crystals (`Y*`).
   - Mandatory formula checks via `compute_hardware_formula` -> `feedback_divider`, `ldo_thermal`, `i2c_pullup`, `crystal_load` (never eyeball math).
   - `query_pcb_layout_and_dfm` (when PCB in scope) -> overlaps/OOB, decoupling `pad_to_pad_mm` & `reversed_polarity`, `power_rail_summary` width/via bottlenecks, `diff_pair_candidates`, `connector_esd_proximity`, `unfilled_zone_count`, `unrouted_nets`.

## 2. Reference Folder & OEM Datasheet Cross-Check
When reference folders, reference projects/BOMs, datasheet links, or web search are available:
1. Explore folders via `read_reference_material(recursive=true)` then search targeted chapters with `keyword=...` (supports PDF `page_offset=`).
2. Audit core ICs across 6 OEM dimensions:
   - **Pinout / EPAD / Physical Package** (catch BGA vs QFN or wrong EPAD net),
   - **Abs Max & Operating Derating** (TVS clamping `Vc < IC Abs Max`, capacitor voltage/DC bias, resistor wattage),
   - **Real `Vref` & Output Formula**,
   - **Typical Application Mandatory Passives** (`BST`, `COMP`, `SS`, `ISET`, `EN`/UVLO, `PG` pull-up),
   - **Power Sequencing, Back-Powering & Errata**,
   - **Datasheet PCB Layout Guidelines**.
3. **Honest gap notice**: If no datasheet is found locally or online, explicitly state `"未检索到 <位号/型号> 原厂资料，待人工核对 datasheet"` — never fabricate verification.

## 3. Severity Grading & Actionable Report
Classify findings clearly with exact refdes, pin numbers, net names, coordinates, and calculated/measured values:
- **`Error`**: Non-functional, chip damage, short/open, back-powering latch-up, BGA-as-QFN package mismatch, reversed polarity, wrong FB voltage, USB-C shorted CC, PCB overlap/OOB, unrouted core nets.
- **`Warning`**: Derating/thermal/ESR risk, missing/distant/reversed decoupling, I2C pull-up violations, large switching loop, single-via high-current bottleneck, shredded GND plane, DFM/tombstoning/via-in-pad.
- **`Unconnected`**: Dangling pins, single-node nets, unrouted ratlines.
- **`Info`**: Missing `TP` test points, missing `MPN`/ratings, overcrowded single-sheet layout needing multi-sheet split + overview sheets.
)";

std::filesystem::path GetExeDirPath()
{
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {};
    const DWORD len       = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (len > 0 && len < static_cast<DWORD>(std::size(buf)))
    {
        return std::filesystem::path(buf, buf + len).parent_path();
    }
#elif defined(__APPLE__)
    uint32_t sz = 0;
    _NSGetExecutablePath(nullptr, &sz);
    if (sz > 1)
    {
        std::string buf(sz, '\0');
        if (_NSGetExecutablePath(buf.data(), &sz) == 0)
        {
            std::error_code ec;
            auto p = std::filesystem::weakly_canonical(std::filesystem::path(buf.c_str()), ec);
            return (ec ? std::filesystem::path(buf.c_str()) : p).parent_path();
        }
    }
#endif
    return {};
}

std::string ReadEnvVarUtf8(const char* name)
{
    if (!name || !*name)
    {
        return {};
    }
#ifdef _WIN32
    char*       raw = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&raw, &len, name) != 0 || !raw)
    {
        return {};
    }
    std::string out(raw);
    std::free(raw);
    return out;
#else
    const char* val = std::getenv(name);
    return val ? std::string(val) : std::string();
#endif
}

bool IsSafeRelativePromptPath(std::string_view raw, std::string& out_norm)
{
    out_norm.clear();
    std::string s = TrimAscii(raw);
    if (s.empty())
    {
        return false;
    }
    std::replace(s.begin(), s.end(), '\\', '/');
    if (s.front() == '/' || s.find(':') != std::string::npos)
    {
        return false;
    }
    std::vector<std::string> parts;
    std::size_t              pos = 0;
    while (pos <= s.size())
    {
        const std::size_t slash = s.find('/', pos);
        const std::string seg =
            (slash == std::string::npos) ? s.substr(pos) : s.substr(pos, slash - pos);
        if (seg == "..")
        {
            return false;
        }
        if (!seg.empty() && seg != ".")
        {
            parts.push_back(seg);
        }
        if (slash == std::string::npos)
        {
            break;
        }
        pos = slash + 1;
    }
    if (parts.empty())
    {
        return false;
    }
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0)
        {
            out_norm.push_back('/');
        }
        out_norm += parts[i];
    }
    return true;
}

std::string NormalizeLineEndings(std::string s)
{
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\r')
        {
            if (i + 1 < s.size() && s[i + 1] == '\n')
            {
                continue;
            }
            out.push_back('\n');
        }
        else
        {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::string ReadSmallUtf8File(const std::filesystem::path& file_path)
{
    std::error_code ec;
    if (file_path.empty() || !std::filesystem::is_regular_file(file_path, ec))
    {
        return {};
    }
    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs.is_open())
    {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string content = oss.str();
    // Strip UTF-8 BOM if edited in Windows Notepad
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF)
    {
        content.erase(0, 3);
    }
    content = NormalizeLineEndings(std::move(content));
    constexpr std::size_t kMaxModuleBytes = 32768;
    if (content.size() > kMaxModuleBytes)
    {
        content.resize(kMaxModuleBytes);
        content += "\n...(truncated to 32KB MCP prompt module limit)\n";
    }
    return content;
}

bool HasMcpPromptFilesInDir(const std::filesystem::path& dir)
{
    if (dir.empty())
    {
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec))
    {
        return false;
    }
    static constexpr const char* kCandidates[] = {
        "manifest.json",
        "rules/00_core_control_rules.md",
        "rules/10_intent_routing.md",
        "skill/SKILL.md",
    };
    for (const char* rel : kCandidates)
    {
        if (std::filesystem::is_regular_file(dir / PathFromUtf8(rel), ec))
        {
            return true;
        }
    }
    return false;
}

std::string TrimTrailingNewlines(std::string s)
{
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t'))
    {
        s.pop_back();
    }
    return s;
}

std::string JoinMarkdownSections(const std::vector<std::string>& parts)
{
    std::string out;
    for (const auto& p : parts)
    {
        const std::string trimmed = TrimTrailingNewlines(p);
        if (trimmed.empty())
        {
            continue;
        }
        if (!out.empty())
        {
            out += "\n\n";
        }
        out += trimmed;
    }
    if (!out.empty())
    {
        out.push_back('\n');
    }
    return out;
}

std::string ExtractReferenceFilename(std::string_view norm_rel_path)
{
    const std::size_t slash = norm_rel_path.rfind('/');
    if (slash == std::string_view::npos)
    {
        return std::string(norm_rel_path);
    }
    return std::string(norm_rel_path.substr(slash + 1));
}

void DiscoverExtraReferenceFiles(
    const std::filesystem::path& root_dir,
    std::vector<std::string>&    in_out_ref_paths)
{
    if (root_dir.empty())
    {
        return;
    }
    std::error_code ec;
    const std::filesystem::path refsDir = root_dir / "skill" / "references";
    if (!std::filesystem::is_directory(refsDir, ec))
    {
        return;
    }
    std::set<std::string> seen;
    for (const auto& existing : in_out_ref_paths)
    {
        seen.insert(ToLowerAscii(existing));
    }
    std::vector<std::string> discovered;
    for (const auto& entry : std::filesystem::directory_iterator(refsDir, ec))
    {
        if (ec || !entry.is_regular_file(ec))
        {
            continue;
        }
        const std::string ext = ToLowerAscii(PathToUtf8(entry.path().extension()));
        if (ext != ".md")
        {
            continue;
        }
        const std::string fname = PathToUtf8(entry.path().filename());
        std::string       norm;
        if (!IsSafeRelativePromptPath("skill/references/" + fname, norm))
        {
            continue;
        }
        if (seen.insert(ToLowerAscii(norm)).second)
        {
            discovered.push_back(std::move(norm));
        }
    }
    std::sort(discovered.begin(), discovered.end());
    for (auto& d : discovered)
    {
        in_out_ref_paths.push_back(std::move(d));
    }
}

}  // namespace

void SetUserMcpPromptOverrideRoot(const std::filesystem::path& dir)
{
    std::lock_guard<std::mutex> lock(OverrideRootMutex());
    OverrideRootStorage() = dir;
}

std::filesystem::path GetUserMcpPromptOverrideRoot()
{
    std::lock_guard<std::mutex> lock(OverrideRootMutex());
    return OverrideRootStorage();
}

std::filesystem::path ResolveBundledMcpPromptDir()
{
    std::vector<std::filesystem::path> candidates;
    const std::filesystem::path exeDir = GetExeDirPath();
    if (!exeDir.empty())
    {
        candidates.push_back(exeDir / "assets" / "prompts" / "mcp");
        candidates.push_back(exeDir / ".." / "SharedSupport" / "prompts" / "mcp");
        candidates.push_back(exeDir / ".." / "Resources" / "prompts" / "mcp");
        candidates.push_back(exeDir / ".." / "assets" / "prompts" / "mcp");
        candidates.push_back(exeDir / ".." / "share" / "kicad" / "prompts" / "mcp");
        candidates.push_back(exeDir / ".." / "share" / "lixteen" / "prompts" / "mcp");
        candidates.push_back(exeDir / ".." / ".." / "assets" / "prompts" / "mcp");
        candidates.push_back(exeDir / ".." / ".." / ".." / "assets" / "prompts" / "mcp");
    }

    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!cwd.empty())
    {
        candidates.push_back(cwd / "assets" / "prompts" / "mcp");
        candidates.push_back(cwd / ".." / "assets" / "prompts" / "mcp");
        candidates.push_back(cwd / ".." / ".." / ".." / "assets" / "prompts" / "mcp");
    }

    for (const auto& cand : candidates)
    {
        if (HasMcpPromptFilesInDir(cand))
        {
            const std::filesystem::path norm = std::filesystem::weakly_canonical(cand, ec);
            return norm.empty() ? cand : norm;
        }
    }
    return {};
}

std::string_view BuiltinMcpPromptContent(std::string_view rel_path)
{
    std::string norm;
    if (!IsSafeRelativePromptPath(rel_path, norm))
    {
        return {};
    }
    if (norm == "manifest.json") return kBuiltinManifestJson;
    if (norm == "rules/00_core_control_rules.md") return kBuiltinCoreControlRules;
    if (norm == "rules/10_intent_routing.md") return kBuiltinIntentRouting;
    if (norm == "rules/20_codex_delta.md") return kBuiltinCodexDelta;
    if (norm == "skill/SKILL.md") return kBuiltinSkillEntry;
    if (norm == "skill/references/10_schematic_design_standards.md") return kBuiltinRef10Schematic;
    if (norm == "skill/references/20_library_and_footprint_guard.md") return kBuiltinRef20Library;
    if (norm == "skill/references/30_pcb_layout_and_routing.md") return kBuiltinRef30Pcb;
    if (norm == "skill/references/40_design_review_and_reference.md") return kBuiltinRef40Review;
    return {};
}

McpPromptBundle LoadMcpPromptBundle(const std::filesystem::path& user_override_dir)
{
    McpPromptBundle bundle;

    std::filesystem::path effUserDir = user_override_dir;
    if (effUserDir.empty())
    {
        const std::string envDir = TrimAscii(ReadEnvVarUtf8("LIXTEEN_MCP_PROMPTS_DIR"));
        if (!envDir.empty())
        {
            effUserDir = PathFromUtf8(envDir);
        }
    }
    if (effUserDir.empty())
    {
        effUserDir = GetUserMcpPromptOverrideRoot();
    }

    const std::filesystem::path bundledDir = ResolveBundledMcpPromptDir();
    const bool                  hasUserDir    = HasMcpPromptFilesInDir(effUserDir);
    const bool                  hasBundledDir = HasMcpPromptFilesInDir(bundledDir);

    std::vector<std::string> agyRuleFiles = {
        "rules/00_core_control_rules.md",
        "rules/10_intent_routing.md",
    };
    std::vector<std::string> codexRuleFiles = {
        "rules/00_core_control_rules.md",
        "rules/10_intent_routing.md",
        "rules/20_codex_delta.md",
    };
    std::string              skillEntryFile = "skill/SKILL.md";
    std::vector<std::string> referenceFiles = {
        "skill/references/10_schematic_design_standards.md",
        "skill/references/20_library_and_footprint_guard.md",
        "skill/references/30_pcb_layout_and_routing.md",
        "skill/references/40_design_review_and_reference.md",
    };

    auto parseSafeList = [](const json& arr, std::vector<std::string>& dst) {
        if (!arr.is_array())
        {
            return;
        }
        std::vector<std::string> next;
        for (const auto& item : arr)
        {
            if (!item.is_string())
            {
                continue;
            }
            std::string norm;
            if (IsSafeRelativePromptPath(item.get<std::string>(), norm))
            {
                next.push_back(std::move(norm));
            }
        }
        if (!next.empty())
        {
            dst = std::move(next);
        }
    };

    auto tryReadManifest = [&](const std::filesystem::path& dir) {
        if (dir.empty())
        {
            return;
        }
        const std::string raw = ReadSmallUtf8File(dir / "manifest.json");
        if (raw.empty())
        {
            return;
        }
        const json mj = json::parse(raw.begin(), raw.end(), nullptr, false);
        if (!mj.is_object())
        {
            return;
        }
        if (mj.contains("version") && mj["version"].is_string())
        {
            const std::string v = TrimAscii(mj["version"].get<std::string>());
            if (!v.empty())
            {
                bundle.version = v;
            }
        }
        if (mj.contains("rules") && mj["rules"].is_object())
        {
            const json& r = mj["rules"];
            if (r.contains("agy"))
            {
                parseSafeList(r["agy"], agyRuleFiles);
            }
            if (r.contains("codex"))
            {
                parseSafeList(r["codex"], codexRuleFiles);
            }
        }
        if (mj.contains("skill") && mj["skill"].is_object())
        {
            const json& sk = mj["skill"];
            if (sk.contains("entry") && sk["entry"].is_string())
            {
                std::string norm;
                if (IsSafeRelativePromptPath(sk["entry"].get<std::string>(), norm))
                {
                    skillEntryFile = std::move(norm);
                }
            }
            if (sk.contains("references") && sk["references"].is_array())
            {
                std::vector<std::string> nextRefs;
                for (const auto& item : sk["references"])
                {
                    if (!item.is_string())
                    {
                        continue;
                    }
                    std::string norm;
                    if (IsSafeRelativePromptPath(item.get<std::string>(), norm))
                    {
                        nextRefs.push_back(std::move(norm));
                    }
                }
                referenceFiles = std::move(nextRefs);
            }
        }
    };

    if (hasBundledDir)
    {
        tryReadManifest(bundledDir);
    }
    if (hasUserDir)
    {
        tryReadManifest(effUserDir);
    }

    // Auto-discover any additional user/bundled markdown playbooks dropped into skill/references/
    if (hasBundledDir)
    {
        DiscoverExtraReferenceFiles(bundledDir, referenceFiles);
    }
    if (hasUserDir)
    {
        DiscoverExtraReferenceFiles(effUserDir, referenceFiles);
    }

    int                  totalModules       = 0;
    int                  userLoadedCount    = 0;
    int                  bundledLoadedCount = 0;
    std::set<std::string> recordedTrace;

    auto resolveFile = [&](const std::string& rel_path, std::string& out_source) -> std::string {
        out_source = "builtin";
        std::string txt;
        if (hasUserDir)
        {
            txt = ReadSmallUtf8File(effUserDir / PathFromUtf8(rel_path));
            if (!TrimAscii(txt).empty())
            {
                out_source = "user";
            }
        }
        if (out_source == "builtin" && hasBundledDir)
        {
            txt = ReadSmallUtf8File(bundledDir / PathFromUtf8(rel_path));
            if (!TrimAscii(txt).empty())
            {
                out_source = "bundled";
            }
        }
        if (out_source == "builtin")
        {
            const std::string_view fallback = BuiltinMcpPromptContent(rel_path);
            if (!fallback.empty())
            {
                txt = std::string(fallback);
            }
        }

        if (recordedTrace.insert(rel_path).second && !txt.empty())
        {
            ++totalModules;
            if (out_source == "user")
            {
                ++userLoadedCount;
            }
            else if (out_source == "bundled")
            {
                ++bundledLoadedCount;
            }
            bundle.loaded_modules.push_back(rel_path + " (" + out_source + ")");
        }
        return txt;
    };

    std::vector<std::string> agySections;
    for (const auto& rel : agyRuleFiles)
    {
        std::string src;
        std::string content = resolveFile(rel, src);
        if (!TrimAscii(content).empty())
        {
            agySections.push_back(std::move(content));
        }
    }
    bundle.agy_agents_md = JoinMarkdownSections(agySections);
    if (bundle.agy_agents_md.empty())
    {
        bundle.agy_agents_md = JoinMarkdownSections({kBuiltinCoreControlRules, kBuiltinIntentRouting});
    }

    std::vector<std::string> codexSections;
    for (const auto& rel : codexRuleFiles)
    {
        std::string src;
        std::string content = resolveFile(rel, src);
        if (!TrimAscii(content).empty())
        {
            codexSections.push_back(std::move(content));
        }
    }
    bundle.codex_agents_block_body = JoinMarkdownSections(codexSections);
    if (bundle.codex_agents_block_body.empty())
    {
        bundle.codex_agents_block_body =
            JoinMarkdownSections({kBuiltinCoreControlRules, kBuiltinIntentRouting, kBuiltinCodexDelta});
    }

    {
        std::string skillSrc;
        bundle.skill_md = resolveFile(skillEntryFile, skillSrc);
        if (TrimAscii(bundle.skill_md).empty())
        {
            bundle.skill_md = std::string(kBuiltinSkillEntry);
        }
        else if (bundle.skill_md.back() != '\n')
        {
            bundle.skill_md.push_back('\n');
        }
    }

    for (const auto& rel : referenceFiles)
    {
        std::string src;
        std::string content = resolveFile(rel, src);
        if (TrimAscii(content).empty())
        {
            continue;
        }
        if (content.back() != '\n')
        {
            content.push_back('\n');
        }
        McpReferenceDoc doc;
        doc.rel_path = rel;
        doc.filename = ExtractReferenceFilename(rel);
        doc.content  = std::move(content);
        doc.source   = std::move(src);
        bundle.skill_references.push_back(std::move(doc));
    }

    if (totalModules > 0 && userLoadedCount == totalModules)
    {
        bundle.source_label     = "user_override";
        bundle.active_directory = PathToUtf8(effUserDir);
    }
    else if (userLoadedCount > 0)
    {
        bundle.source_label     = "user_override(partial)";
        bundle.active_directory = PathToUtf8(effUserDir);
    }
    else if (bundledLoadedCount > 0)
    {
        bundle.source_label     = "bundled_assets";
        bundle.active_directory = PathToUtf8(bundledDir);
    }
    else
    {
        bundle.source_label = "builtin";
        bundle.active_directory.clear();
    }

    return bundle;
}

bool EnsureUserMcpPromptTemplates(
    const std::filesystem::path& user_override_dir,
    std::string*                 err_out)
{
    std::vector<lixteen::ai::PromptFileEntry> entries;
    lixteen::ai::PromptSyncSummary            summary;
    return lixteen::ai::SyncAndListPromptSuite(
        lixteen::ai::PromptSuiteKind::Mcp, user_override_dir, entries, &summary, err_out);
}

}  // namespace lixteen::agent
