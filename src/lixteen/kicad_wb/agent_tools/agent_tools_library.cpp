#include "kicad_wb/agent_tools/agent_tools_handlers.h"
#include "lixteen/library/ipc7351_wizard.h"

using namespace lixteen::wb::host_detail;

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleLibSearchSymbols(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    const std::string qRaw = argsObj.value("query", "");
    std::string qLow;
    for (const char c : qRaw) qLow.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    const std::string cat    = argsObj.value("category", "all");
    const int         offset = std::max(0, argsObj.value("offset", 0));
    const int         limit  = std::clamp(argsObj.value("limit", 25), 1, 200);

    struct SymHit
    {
        std::string lib_id;
        std::string source;
        std::string description;
    };
    std::vector<SymHit> hits;
    std::set<std::string> seen;

    auto matches = [&](std::string_view id, std::string_view desc) -> bool
    {
        if (qLow.empty()) return true;
        std::string hay;
        for (const char c : id) hay.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        hay.push_back(' ');
        for (const char c : desc) hay.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        return hay.find(qLow) != std::string::npos;
    };

    const bool hasProj = (self.m_managerFrame && self.m_managerFrame->IsProjectActive());
    const std::string nick = self.activeAgentLibNick();
    if (hasProj && (cat == "all" || cat == "project"))
    {
        const std::filesystem::path symFile =
            std::filesystem::path(self.m_managerFrame->Prj().GetProjectPath().wc_str()) / (nick + ".kicad_sym");
        const std::string raw = ReadWholeTextFile(symFile);
        std::size_t pos = 0;
        while ((pos = raw.find("\t(symbol \"", pos)) != std::string::npos)
        {
            const std::size_t s = pos + 10;
            const std::size_t e = raw.find('"', s);
            if (e == std::string::npos) break;
            const std::string nm = raw.substr(s, e - s);
            const std::string id = nick + ":" + nm;
            const bool isUnitSuffix =
                (nm.size() >= 4 && nm.compare(nm.size() - 4, 4, "_0_1") == 0) ||
                (nm.size() >= 4 && nm.compare(nm.size() - 4, 4, "_1_1") == 0);
            if (!isUnitSuffix)
            {
                if (seen.insert(id).second && matches(id, "project local symbol"))
                {
                    hits.push_back({id, "project", "工程自包含本地库符号"});
                }
            }
            pos = e + 1;
        }
    }

    if (cat == "all" || cat == "builtin")
    {
        for (const std::string& tmpl : lixteen::agent::ListBuiltinSymbolTemplates())
        {
            lixteen::agent::SynthSymbolSpec sp;
            (void)lixteen::agent::TryBuildBuiltinSymbolSpec(tmpl, sp);
            const std::string id = hasProj ? (nick + ":" + tmpl) : ("builtin:" + tmpl);
            if (seen.insert(id).second && matches(id, sp.description))
            {
                hits.push_back({id, "builtin", sp.description});
            }
        }
    }

    if (cat == "all" || cat == "global" || cat == "project")
    {
        LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
        for (LIBRARY_TABLE_ROW* row : mgr.Rows(LIBRARY_TABLE_TYPE::SYMBOL))
        {
            if (!row || row->Disabled()) continue;
            const std::string libN = SafeUtf8(row->Nickname());
            if (hasProj && libN == nick) continue;
            if (cat == "project" && row->Scope() != LIBRARY_TABLE_SCOPE::PROJECT) continue;
            if (cat == "global" && row->Scope() != LIBRARY_TABLE_SCOPE::GLOBAL) continue;

            const std::string desc = SafeUtf8(row->Description());
            const std::string rowId = libN + ":*";
            const std::optional<wxString> fullUri = mgr.GetFullURI(row, true);
            if (fullUri && wxFileExists(*fullUri))
            {
                std::ifstream ifs(std::filesystem::path(fullUri->wc_str()), std::ios::binary);
                if (ifs.is_open())
                {
                    auto isSubUnitName = [](std::string_view nm) -> bool
                    {
                        // Filter KiCad internal sub-unit names like "Foo_0_1" or "Foo_1_1"
                        const std::size_t u2 = nm.rfind('_');
                        if (u2 == std::string_view::npos || u2 + 1 >= nm.size()) return false;
                        for (std::size_t k = u2 + 1; k < nm.size(); ++k)
                            if (!std::isdigit(static_cast<unsigned char>(nm[k]))) return false;
                        const std::size_t u1 = nm.rfind('_', u2 - 1);
                        if (u1 == std::string_view::npos || u1 + 1 >= u2) return false;
                        for (std::size_t k = u1 + 1; k < u2; ++k)
                            if (!std::isdigit(static_cast<unsigned char>(nm[k]))) return false;
                        return true;
                    };
                    std::string line;
                    while (std::getline(ifs, line) && hits.size() < 400)
                    {
                        // Top-level KiCad symbols have 1 tab or 1-2 spaces before `(symbol "`
                        std::size_t lead = 0;
                        while (lead < line.size() && (line[lead] == ' ' || line[lead] == '\t')) ++lead;
                        if (lead > 2 || (lead >= 2 && line[0] == '\t' && line[1] == '\t')) continue;
                        if (line.compare(lead, 9, "(symbol \"") != 0) continue;
                        const std::size_t q1 = lead + 9;
                        const std::size_t q2 = line.find('"', q1);
                        if (q2 == std::string::npos) continue;
                        const std::string sname = line.substr(q1, q2 - q1);
                        if (isSubUnitName(sname)) continue;
                        const std::string id = libN + ":" + sname;
                        if (seen.insert(id).second && matches(id, desc))
                        {
                            hits.push_back({id, row->Scope() == LIBRARY_TABLE_SCOPE::PROJECT ? "project" : "global", desc});
                        }
                    }
                    continue;
                }
            }
            if (seen.insert(rowId).second && matches(rowId, desc))
            {
                hits.push_back({rowId, "global_lib", desc});
            }
        }
    }

    nlohmann::json items = nlohmann::json::array();
    for (int i = offset; i < static_cast<int>(hits.size()) && static_cast<int>(items.size()) < limit; ++i)
    {
        const auto& h = hits[static_cast<std::size_t>(i)];
        items.push_back({{"lib_id", h.lib_id}, {"source", h.source}, {"description", h.description}});
    }
    const nlohmann::json out = {
        {"ok", true},
        {"pagination", {
            {"offset", offset},
            {"limit", limit},
            {"total_matched", static_cast<int>(hits.size())},
            {"returned", static_cast<int>(items.size())},
            {"has_more", (offset + static_cast<int>(items.size())) < static_cast<int>(hits.size())},
        }},
        {"items", items},
    };
    return {true, out.dump(), "检索到 " + std::to_string(hits.size()) + " 个匹配符号"};
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleLibSearchFootprints(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    const std::string qRaw = argsObj.value("query", "");
    std::string qLow;
    for (const char c : qRaw) qLow.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    const int padFilter = argsObj.value("pad_count", 0);
    const int offset    = std::max(0, argsObj.value("offset", 0));
    const int limit     = std::clamp(argsObj.value("limit", 25), 1, 200);

    struct FpHit
    {
        std::string fp_id;
        std::string source;
        int         pad_count = 0;
    };
    std::vector<FpHit> hits;
    std::set<std::string> seen;

    auto matches = [&](std::string_view id, int pcnt) -> bool
    {
        if (padFilter > 0 && pcnt > 0 && pcnt != padFilter) return false;
        if (qLow.empty()) return true;
        std::string low;
        for (const char c : id) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        return low.find(qLow) != std::string::npos;
    };

    const bool hasProj = (self.m_managerFrame && self.m_managerFrame->IsProjectActive());
    const std::string nick = self.activeAgentLibNick();
    std::error_code ec;
    if (hasProj)
    {
        const std::filesystem::path prettyDir =
            std::filesystem::path(self.m_managerFrame->Prj().GetProjectPath().wc_str()) / (nick + ".pretty");
        if (std::filesystem::is_directory(prettyDir, ec))
        {
            for (const auto& entry : std::filesystem::directory_iterator(prettyDir, ec))
            {
                if (!entry.is_regular_file(ec) || entry.path().extension() != ".kicad_mod") continue;
                const std::string id = nick + ":" + entry.path().stem().string();
                lixteen::agent::SynthFootprintSpec fsp;
                std::vector<lixteen::agent::SynthFootprintPadInfo> pads;
                if (lixteen::agent::TryInferFootprintSpecFromName(entry.path().stem().string(), fsp))
                {
                    (void)lixteen::agent::SynthesizeKiCadFootprintMod(fsp, &pads);
                }
                const int pcnt = static_cast<int>(pads.size());
                if (seen.insert(id).second && matches(id, pcnt))
                {
                    hits.push_back({id, "project", pcnt});
                }
            }
        }
    }

    for (const std::string& tmpl : lixteen::agent::ListBuiltinFootprintTemplates())
    {
        lixteen::agent::SynthFootprintSpec fsp;
        (void)lixteen::agent::TryInferFootprintSpecFromName(tmpl, fsp);
        std::vector<lixteen::agent::SynthFootprintPadInfo> pads;
        (void)lixteen::agent::SynthesizeKiCadFootprintMod(fsp, &pads);
        const int         pcnt = static_cast<int>(pads.size());
        const std::string id   = hasProj ? (nick + ":" + tmpl) : ("builtin:" + tmpl);
        if (seen.insert(id).second && matches(id, pcnt))
        {
            hits.push_back({id, "builtin", pcnt});
        }
    }

    auto parseKicadModQuick = [](const std::filesystem::path& modPath,
                                 std::vector<lixteen::agent::SynthFootprintPadInfo>* outPads,
                                 double* outCw, double* outCh) -> int
    {
        std::ifstream ifs(modPath, std::ios::binary);
        if (!ifs.is_open()) return 0;
        const std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        int padCount = 0;
        double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
        std::size_t pos = 0;
        while ((pos = content.find("(pad ", pos)) != std::string::npos)
        {
            // Extract balanced `(pad ...)` S-expression block
            int depth = 0;
            bool inStr = false;
            std::size_t end = pos;
            for (; end < content.size(); ++end)
            {
                const char ch = content[end];
                if (inStr)
                {
                    if (ch == '\\' && end + 1 < content.size()) { ++end; continue; }
                    if (ch == '"') inStr = false;
                }
                else
                {
                    if (ch == '"') inStr = true;
                    else if (ch == '(') ++depth;
                    else if (ch == ')') { if (--depth == 0) { ++end; break; } }
                }
            }
            const std::string blk = content.substr(pos, end - pos);
            pos = end;

            lixteen::agent::SynthFootprintPadInfo pi;
            // Parse pad number, type, shape after "(pad "
            std::size_t p = 5;
            while (p < blk.size() && std::isspace(static_cast<unsigned char>(blk[p]))) ++p;
            if (p < blk.size() && blk[p] == '"')
            {
                ++p;
                const std::size_t q2 = blk.find('"', p);
                if (q2 != std::string::npos) { pi.number = blk.substr(p, q2 - p); p = q2 + 1; }
            }
            else
            {
                const std::size_t sp = blk.find_first_of(" \t\r\n)", p);
                if (sp != std::string::npos) { pi.number = blk.substr(p, sp - p); p = sp; }
            }
            auto nextTok = [&](std::size_t& cur) -> std::string
            {
                while (cur < blk.size() && std::isspace(static_cast<unsigned char>(blk[cur]))) ++cur;
                const std::size_t st = cur;
                while (cur < blk.size() && !std::isspace(static_cast<unsigned char>(blk[cur])) && blk[cur] != ')') ++cur;
                return blk.substr(st, cur - st);
            };
            pi.pad_type = nextTok(p);
            pi.shape    = nextTok(p);

            auto parsePairAfter = [&](const char* key, double& a, double& b) -> bool
            {
                const std::size_t kp = blk.find(key);
                if (kp == std::string::npos) return false;
                const char* s = blk.c_str() + kp + std::strlen(key);
                char* e1 = nullptr;
                char* e2 = nullptr;
                a = std::strtod(s, &e1);
                if (e1 == s) return false;
                b = std::strtod(e1, &e2);
                return e2 != e1;
            };
            (void)parsePairAfter("(at ", pi.x_mm, pi.y_mm);
            (void)parsePairAfter("(size ", pi.width_mm, pi.height_mm);
            if (const std::size_t dp = blk.find("(drill "); dp != std::string::npos)
            {
                const char* s = blk.c_str() + dp + 7;
                while (*s && (*s == ' ' || *s == '\t')) ++s;
                if (std::strncmp(s, "oval", 4) == 0) s += 4;
                pi.drill_mm = std::strtod(s, nullptr);
            }

            minX = std::min(minX, pi.x_mm - pi.width_mm * 0.5);
            maxX = std::max(maxX, pi.x_mm + pi.width_mm * 0.5);
            minY = std::min(minY, pi.y_mm - pi.height_mm * 0.5);
            maxY = std::max(maxY, pi.y_mm + pi.height_mm * 0.5);
            if (outPads) outPads->push_back(std::move(pi));
            ++padCount;
        }
        if (outCw && outCh)
        {
            *outCw = (maxX > minX) ? (maxX - minX + 0.6) : 0.0;
            *outCh = (maxY > minY) ? (maxY - minY + 0.6) : 0.0;
        }
        return padCount;
    };

    LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
    for (LIBRARY_TABLE_ROW* row : mgr.Rows(LIBRARY_TABLE_TYPE::FOOTPRINT))
    {
        if (!row || row->Disabled()) continue;
        const std::string libN = SafeUtf8(row->Nickname());
        if (hasProj && libN == nick) continue;
        const std::optional<wxString> fullUri = mgr.GetFullURI(row, true);
        if (fullUri && wxDirExists(*fullUri))
        {
            const std::filesystem::path dirP(fullUri->wc_str());
            for (const auto& entry : std::filesystem::directory_iterator(dirP, ec))
            {
                if (!entry.is_regular_file(ec) || entry.path().extension() != ".kicad_mod") continue;
                const std::string id = libN + ":" + entry.path().stem().string();
                if (!qLow.empty())
                {
                    std::string low;
                    for (const char c : id) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
                    if (low.find(qLow) == std::string::npos) continue;
                }
                const int pcnt = parseKicadModQuick(entry.path(), nullptr, nullptr, nullptr);
                if (padFilter > 0 && pcnt != padFilter) continue;
                if (seen.insert(id).second)
                {
                    hits.push_back({id, row->Scope() == LIBRARY_TABLE_SCOPE::PROJECT ? "project" : "global", pcnt});
                }
                if (hits.size() >= 400) break;
            }
        }
    }

    nlohmann::json items = nlohmann::json::array();
    for (int i = offset; i < static_cast<int>(hits.size()) && static_cast<int>(items.size()) < limit; ++i)
    {
        const auto& h = hits[static_cast<std::size_t>(i)];
        items.push_back({{"footprint_id", h.fp_id}, {"source", h.source}, {"pad_count", h.pad_count}});
    }
    const nlohmann::json out = {
        {"ok", true},
        {"pagination", {
            {"offset", offset},
            {"limit", limit},
            {"total_matched", static_cast<int>(hits.size())},
            {"returned", static_cast<int>(items.size())},
            {"has_more", (offset + static_cast<int>(items.size())) < static_cast<int>(hits.size())},
        }},
        {"items", items},
    };
    return {true, out.dump(), "检索到 " + std::to_string(hits.size()) + " 个匹配封装"};
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleLibInspectPartDetail(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    const std::string symId = argsObj.value("symbol_id", "");
    const std::string fpId  = argsObj.value("footprint_id", "");
    if (symId.empty() && fpId.empty())
    {
        return {false, R"({"ok":false,"error":"必须提供 symbol_id 或 footprint_id"})", "参数缺失"};
    }

    nlohmann::json out = {{"ok", true}};
    if (!symId.empty())
    {
        bool inspectedViaSch = false;
        if (self.m_managerFrame && self.m_managerFrame->IsProjectActive() &&
            symId.find(':') != std::string::npos && self.openOrEnsurePlayer(FRAME_SCH, false))
        {
            lixteen::agent::SchMutationCommand cmd;
            cmd.action = "inspect_lib_symbol";
            lixteen::agent::SchPlaceSymbolSpec sp;
            sp.lib_id = symId;
            cmd.symbols.push_back(sp);
            std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(cmd);
            self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

            lixteen::agent::EditorMutationReply reply;
            if (lixteen::agent::ParseEditorMutationReplyJson(payload, reply) && reply.ok &&
                !reply.sheet_symbols.empty())
            {
                const auto& sinfo = reply.sheet_symbols.front();
                nlohmann::json pinsArr = nlohmann::json::array();
                for (const auto& p : sinfo.pins)
                {
                    pinsArr.push_back({
                        {"number", p.number},
                        {"name", p.name},
                        {"electrical_type", p.elec_type},
                        {"offset_x_mm", p.x_mm},
                        {"offset_y_mm", p.y_mm},
                        {"out_dx", p.out_dx},
                        {"out_dy", p.out_dy},
                    });
                }
                out["symbol"] = {
                    {"symbol_id", sinfo.lib_id},
                    {"reference_prefix", sinfo.ref},
                    {"default_value", sinfo.value},
                    {"default_footprint", sinfo.footprint},
                    {"is_power", sinfo.is_power},
                    {"body_width_mm", sinfo.body_max_x_mm - sinfo.body_min_x_mm},
                    {"body_height_mm", sinfo.body_max_y_mm - sinfo.body_min_y_mm},
                    {"pins", pinsArr},
                };
                inspectedViaSch = true;
            }
        }

        if (!inspectedViaSch)
        {
            lixteen::agent::SynthSymbolSpec tmplSpec;
            if (lixteen::agent::TryBuildBuiltinSymbolSpec(symId, tmplSpec))
            {
                std::vector<lixteen::agent::SynthSymbolPinInfo> pins;
                double bw = 0.0, bh = 0.0;
                (void)lixteen::agent::SynthesizeKiCadSymbolEntry(tmplSpec, &pins, &bw, &bh);
                nlohmann::json pinsArr = nlohmann::json::array();
                for (const auto& p : pins)
                {
                    pinsArr.push_back({
                        {"number", p.number},
                        {"name", p.name},
                        {"electrical_type", p.electrical_type},
                        {"offset_x_mm", p.offset_x_mm},
                        {"offset_y_mm", p.offset_y_mm},
                        {"out_dx", p.out_dx},
                        {"out_dy", p.out_dy},
                    });
                }
                out["symbol"] = {
                    {"symbol_id", symId},
                    {"reference_prefix", tmplSpec.reference_prefix},
                    {"default_value", tmplSpec.default_value},
                    {"default_footprint", tmplSpec.default_footprint},
                    {"is_power", tmplSpec.is_power},
                    {"body_width_mm", bw},
                    {"body_height_mm", bh},
                    {"pins", pinsArr},
                };
            }
            else
            {
                return {false, nlohmann::json({{"ok", false}, {"error", "未找到符号定义: " + symId}}).dump(), "未找到符号"};
            }
        }
    }

    if (!fpId.empty())
    {
        std::vector<lixteen::agent::SynthFootprintPadInfo> pads;
        double cw = 0.0, ch = 0.0;
        bool   parsedFromDisk = false;
        std::string sourceTag = "builtin_template";

        // First resolve real `.kicad_mod` on disk (project or global footprint library) so pad count & coordinates are exact!
        if (const std::size_t col = fpId.find(':'); col != std::string::npos)
        {
            const std::string libNick = fpId.substr(0, col);
            const std::string fpStem  = fpId.substr(col + 1);
            LIBRARY_MANAGER&  mgr     = Pgm().GetLibraryManager();
            for (LIBRARY_TABLE_ROW* row : mgr.Rows(LIBRARY_TABLE_TYPE::FOOTPRINT))
            {
                if (!row || row->Disabled()) continue;
                if (SafeUtf8(row->Nickname()) != libNick) continue;
                const std::optional<wxString> fullUri = mgr.GetFullURI(row, true);
                if (fullUri && wxDirExists(*fullUri))
                {
                    const std::filesystem::path modFile =
                        std::filesystem::path(fullUri->wc_str()) / (fpStem + ".kicad_mod");
                    std::error_code fec;
                    if (std::filesystem::is_regular_file(modFile, fec))
                    {
                        std::ifstream ifs(modFile, std::ios::binary);
                        if (ifs.is_open())
                        {
                            const std::string content((std::istreambuf_iterator<char>(ifs)),
                                                      std::istreambuf_iterator<char>());
                            double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
                            std::size_t pos = 0;
                            while ((pos = content.find("(pad ", pos)) != std::string::npos)
                            {
                                int depth = 0;
                                bool inStr = false;
                                std::size_t end = pos;
                                for (; end < content.size(); ++end)
                                {
                                    const char chC = content[end];
                                    if (inStr)
                                    {
                                        if (chC == '\\' && end + 1 < content.size()) { ++end; continue; }
                                        if (chC == '"') inStr = false;
                                    }
                                    else
                                    {
                                        if (chC == '"') inStr = true;
                                        else if (chC == '(') ++depth;
                                        else if (chC == ')') { if (--depth == 0) { ++end; break; } }
                                    }
                                }
                                const std::string blk = content.substr(pos, end - pos);
                                pos = end;

                                lixteen::agent::SynthFootprintPadInfo pi;
                                std::size_t p = 5;
                                while (p < blk.size() && std::isspace(static_cast<unsigned char>(blk[p]))) ++p;
                                if (p < blk.size() && blk[p] == '"')
                                {
                                    ++p;
                                    const std::size_t q2 = blk.find('"', p);
                                    if (q2 != std::string::npos) { pi.number = blk.substr(p, q2 - p); p = q2 + 1; }
                                }
                                else
                                {
                                    const std::size_t sp = blk.find_first_of(" \t\r\n)", p);
                                    if (sp != std::string::npos) { pi.number = blk.substr(p, sp - p); p = sp; }
                                }
                                auto nextTok = [&](std::size_t& cur) -> std::string
                                {
                                    while (cur < blk.size() && std::isspace(static_cast<unsigned char>(blk[cur]))) ++cur;
                                    const std::size_t st = cur;
                                    while (cur < blk.size() && !std::isspace(static_cast<unsigned char>(blk[cur])) && blk[cur] != ')') ++cur;
                                    return blk.substr(st, cur - st);
                                };
                                pi.pad_type = nextTok(p);
                                pi.shape    = nextTok(p);
                                auto parsePairAfter = [&](const char* key, double& a, double& b) -> bool
                                {
                                    const std::size_t kp = blk.find(key);
                                    if (kp == std::string::npos) return false;
                                    const char* s = blk.c_str() + kp + std::strlen(key);
                                    char* e1 = nullptr;
                                    char* e2 = nullptr;
                                    a = std::strtod(s, &e1);
                                    if (e1 == s) return false;
                                    b = std::strtod(e1, &e2);
                                    return e2 != e1;
                                };
                                (void)parsePairAfter("(at ", pi.x_mm, pi.y_mm);
                                (void)parsePairAfter("(size ", pi.width_mm, pi.height_mm);
                                if (const std::size_t dp = blk.find("(drill "); dp != std::string::npos)
                                {
                                    const char* s = blk.c_str() + dp + 7;
                                    while (*s && (*s == ' ' || *s == '\t')) ++s;
                                    if (std::strncmp(s, "oval", 4) == 0) s += 4;
                                    pi.drill_mm = std::strtod(s, nullptr);
                                }
                                minX = std::min(minX, pi.x_mm - pi.width_mm * 0.5);
                                maxX = std::max(maxX, pi.x_mm + pi.width_mm * 0.5);
                                minY = std::min(minY, pi.y_mm - pi.height_mm * 0.5);
                                maxY = std::max(maxY, pi.y_mm + pi.height_mm * 0.5);
                                pads.push_back(std::move(pi));
                            }
                            if (!pads.empty())
                            {
                                cw = (maxX > minX) ? (maxX - minX + 0.6) : 0.0;
                                ch = (maxY > minY) ? (maxY - minY + 0.6) : 0.0;
                                parsedFromDisk = true;
                                sourceTag = (row->Scope() == LIBRARY_TABLE_SCOPE::PROJECT) ? "project_mod" : "global_mod";
                            }
                        }
                        break;
                    }
                }
            }
        }

        if (!parsedFromDisk)
        {
            lixteen::agent::SynthFootprintSpec fsp;
            if (lixteen::agent::TryInferFootprintSpecFromName(fpId, fsp))
            {
                (void)lixteen::agent::SynthesizeKiCadFootprintMod(fsp, &pads, &cw, &ch);
            }
        }

        if (!pads.empty())
        {
            nlohmann::json padsArr = nlohmann::json::array();
            for (const auto& pd : pads)
            {
                padsArr.push_back({
                    {"number", pd.number},
                    {"pad_type", pd.pad_type},
                    {"shape", pd.shape},
                    {"x_mm", pd.x_mm},
                    {"y_mm", pd.y_mm},
                    {"width_mm", pd.width_mm},
                    {"height_mm", pd.height_mm},
                    {"drill_mm", pd.drill_mm},
                });
            }
            out["footprint"] = {
                {"footprint_id", fpId},
                {"source", sourceTag},
                {"pad_count", static_cast<int>(pads.size())},
                {"courtyard_width_mm", cw},
                {"courtyard_height_mm", ch},
                {"pads", padsArr},
            };
        }
        else
        {
            out["footprint"] = {{"footprint_id", fpId}, {"note", "未在库路径中找到对应 .kicad_mod 文件且非内置参数化封装模板"}};
        }
    }
    return {true, out.dump(), "已读取器件引脚与封装详情"};
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleLibGenerateSymbolAndFootprint(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    if (!self.m_managerFrame || !self.m_managerFrame->IsProjectActive())
    {
        return {false, R"({"ok":false,"error":"当前未打开工程"})", "未打开工程"};
    }
    const std::string rawName = argsObj.value("name", "");
    if (rawName.empty())
    {
        return {false, R"({"ok":false,"error":"name 不能为空"})", "参数缺失"};
    }

    lixteen::agent::SynthSymbolSpec symSpec;
    const bool hadBuiltin = lixteen::agent::TryBuildBuiltinSymbolSpec(rawName, symSpec);
    if (!hadBuiltin)
    {
        symSpec.name             = rawName;
        symSpec.archetype        = argsObj.value("archetype", "ic");
        symSpec.reference_prefix = argsObj.value("reference_prefix", "U");
        symSpec.default_value    = argsObj.value("default_value", rawName);
        symSpec.description      = argsObj.value("description", "Lixteen AI parametric symbol");
    }
    else
    {
        if (argsObj.contains("archetype")) symSpec.archetype = argsObj["archetype"].get<std::string>();
        if (argsObj.contains("reference_prefix")) symSpec.reference_prefix = argsObj["reference_prefix"].get<std::string>();
        if (argsObj.contains("default_value")) symSpec.default_value = argsObj["default_value"].get<std::string>();
        if (argsObj.contains("description")) symSpec.description = argsObj["description"].get<std::string>();
    }

    if (argsObj.contains("unit_names") && argsObj["unit_names"].is_array())
    {
        symSpec.unit_names.clear();
        for (const auto& un : argsObj["unit_names"])
        {
            if (un.is_string())
                symSpec.unit_names.push_back(un.get<std::string>());
        }
    }

    if (argsObj.contains("pins") && argsObj["pins"].is_array() && !argsObj["pins"].empty())
    {
        symSpec.pins.clear();
        for (const auto& p : argsObj["pins"])
        {
            if (!p.is_object()) continue;
            std::string pinNum = "1";
            if (p.contains("number"))
            {
                if (p["number"].is_string()) pinNum = p["number"].get<std::string>();
                else if (p["number"].is_number_integer()) pinNum = std::to_string(p["number"].get<int>());
            }
            std::string rawElec = "passive";
            if (p.contains("electrical_type") && p["electrical_type"].is_string())
                rawElec = p["electrical_type"].get<std::string>();
            else if (p.contains("type") && p["type"].is_string())
                rawElec = p["type"].get<std::string>();
            else if (p.contains("elec_type") && p["elec_type"].is_string())
                rawElec = p["elec_type"].get<std::string>();

            std::string rawSide = "left";
            if (p.contains("side") && p["side"].is_string())
                rawSide = p["side"].get<std::string>();
            else if (p.contains("orientation") && p["orientation"].is_string())
                rawSide = p["orientation"].get<std::string>();
            else if (p.contains("position") && p["position"].is_string())
                rawSide = p["position"].get<std::string>();

            const int pinUnit = (p.contains("unit") && p["unit"].is_number_integer())
                                    ? std::max(1, p["unit"].get<int>())
                                    : 1;

            lixteen::agent::SynthPinSpec sp;
            sp.number          = pinNum;
            sp.name            = p.value("name", "~");
            sp.electrical_type = lixteen::agent::NormalizePinElectricalType(rawElec);
            sp.side            = lixteen::agent::NormalizePinSide(rawSide);
            sp.unit            = pinUnit;
            symSpec.pins.push_back(std::move(sp));
        }
    }

    const std::string nick = self.activeAgentLibNick();
    lixteen::agent::SynthFootprintSpec fpSpec;
    std::string rawFpName       = symSpec.default_footprint;
    int         pinsHorizontal  = 0;
    int         pinsVertical    = 0;
    double      leadSpanNomMm   = 0.0;
    double      leadSpanYNomMm  = 0.0;
    std::string excludedBalls;
    if (argsObj.contains("package_spec") && argsObj["package_spec"].is_object())
    {
        const auto& ps = argsObj["package_spec"];
        rawFpName                 = ps.value("footprint_name", ps.value("package_type", ""));
        fpSpec.package_type       = ps.value("package_type", "");
        fpSpec.pin_count          = ps.value("pin_count", static_cast<int>(symSpec.pins.size()));
        fpSpec.pitch_mm           = ps.value("pitch_mm", 0.0);
        fpSpec.body_width_mm      = ps.value("body_width_mm", 0.0);
        fpSpec.body_height_mm     = ps.value("body_height_mm", 0.0);
        const double epSq         = ps.value("exposed_pad_mm", 0.0);
        fpSpec.exposed_pad_w_mm   = ps.value("exposed_pad_w_mm", epSq);
        fpSpec.exposed_pad_h_mm   = ps.value("exposed_pad_h_mm", epSq);
        fpSpec.exposed_pad_number = ps.value("exposed_pad_number", "");
        fpSpec.thermal_via_rows   = ps.value("thermal_via_rows", 0);
        fpSpec.thermal_via_cols   = ps.value("thermal_via_cols", 0);
        fpSpec.bga_rows           = ps.value("bga_rows", 0);
        fpSpec.bga_cols           = ps.value("bga_cols", 0);
        fpSpec.ball_diameter_mm   = ps.value("ball_diameter_mm", 0.0);
        fpSpec.bga_perimeter_rows = ps.value("bga_perimeter_rows", 0);

        pinsHorizontal = ps.value("pins_horizontal", ps.value("pins_top_bottom", ps.value("nx", 0)));
        pinsVertical   = ps.value("pins_vertical", ps.value("pins_left_right", ps.value("ny", 0)));
        leadSpanNomMm  = ps.value("lead_span_nom_mm", ps.value("lead_span_x_mm", 0.0));
        leadSpanYNomMm = ps.value("lead_span_y_nom_mm", ps.value("lead_span_y_mm", 0.0));

        auto extractExcluded = [&](const char* key)
        {
            if (!ps.contains(key)) return;
            if (ps[key].is_string())
            {
                excludedBalls = ps[key].get<std::string>();
            }
            else if (ps[key].is_array())
            {
                std::string joined;
                for (const auto& el : ps[key])
                {
                    if (!el.is_string()) continue;
                    if (!joined.empty()) joined.push_back(',');
                    joined += el.get<std::string>();
                }
                excludedBalls = std::move(joined);
            }
        };
        extractExcluded("excluded_balls");
        if (excludedBalls.empty()) extractExcluded("depopulated_balls");
    }
    if (rawFpName.empty())
    {
        rawFpName = "Pkg_" + rawName;
    }
    if (const std::size_t col = rawFpName.rfind(':'); col != std::string::npos)
    {
        rawFpName = rawFpName.substr(col + 1);
    }
    fpSpec.name = rawFpName;
    for (const auto& p : symSpec.pins)
    {
        fpSpec.pin_numbers.push_back(p.number);
    }

    // Normalize BGA/WLCSP package_type aliases and enforce BGA auto-guard so BGA chips never silently downgrade to QFN.
    auto toLowerStr = [](std::string s)
    {
        for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    };
    const std::string lowPkgType = toLowerStr(fpSpec.package_type);
    const std::string lowHint    = toLowerStr(rawFpName + " " + rawName + " " + symSpec.description);
    const bool nameSaysWlcsp = (lowPkgType.find("wlcsp") != std::string::npos || lowPkgType == "csp" ||
                                lowHint.find("wlcsp") != std::string::npos ||
                                lowHint.find("csp-") != std::string::npos || lowHint.find("csp_") != std::string::npos);
    const bool nameSaysBga   = (lowPkgType.find("bga") != std::string::npos ||
                                lowHint.find("bga") != std::string::npos ||
                                (fpSpec.bga_rows >= 2 && fpSpec.bga_cols >= 2) ||
                                lixteen::agent::IsBgaBallGridPins(fpSpec.pin_numbers));
    if (nameSaysWlcsp || nameSaysBga)
    {
        fpSpec.package_type       = nameSaysWlcsp ? "wlcsp" : "bga";
        fpSpec.exposed_pad_w_mm   = 0.0;
        fpSpec.exposed_pad_h_mm   = 0.0;
        fpSpec.exposed_pad_number.clear();
        fpSpec.thermal_via_rows   = 0;
        fpSpec.thermal_via_cols   = 0;
    }

    lixteen::agent::SynthFootprintSpec inferred;
    if (lixteen::agent::TryInferFootprintSpecFromName(rawFpName, inferred))
    {
        if (fpSpec.package_type.empty()) fpSpec.package_type = inferred.package_type;
        if (fpSpec.pin_count <= 0) fpSpec.pin_count = inferred.pin_count;
        if (fpSpec.pitch_mm <= 0.0) fpSpec.pitch_mm = inferred.pitch_mm;
        if (fpSpec.body_width_mm <= 0.0) fpSpec.body_width_mm = inferred.body_width_mm;
        if (fpSpec.body_height_mm <= 0.0) fpSpec.body_height_mm = inferred.body_height_mm;
    }
    if (fpSpec.pin_count <= 0)
    {
        fpSpec.pin_count = std::max<int>(2, static_cast<int>(symSpec.pins.size()));
    }

    const std::string fullFpId = nick + ":" + fpSpec.name;
    symSpec.default_footprint  = fullFpId;

    std::string usedNick, err;
    std::filesystem::path symFile, prettyDir;
    if (!self.ensureAgentProjectLibsReady({symSpec}, {fpSpec}, usedNick, symFile, prettyDir, err))
    {
        return {false, nlohmann::json({{"ok", false}, {"error", err}}).dump(), "建库失败"};
    }

    std::vector<lixteen::agent::SynthSymbolPinInfo> pinInfos;
    double bw = 0.0, bh = 0.0;
    (void)lixteen::agent::SynthesizeKiCadSymbolEntry(symSpec, &pinInfos, &bw, &bh);

    std::vector<lixteen::agent::SynthFootprintPadInfo> padInfos;
    double cw = 0.0, ch = 0.0;
    const bool useIpc7351CustomFp = (pinsHorizontal > 0 || pinsVertical > 0 || !excludedBalls.empty());
    if (useIpc7351CustomFp)
    {
        lixteen::library::IpcPackageArchetype ipcArch = lixteen::library::IpcPackageArchetype::QFN_DFN;
        if (nameSaysBga || nameSaysWlcsp)
            ipcArch = lixteen::library::IpcPackageArchetype::BGA;
        else if (lowPkgType.find("qfp") != std::string::npos || lowHint.find("qfp") != std::string::npos)
            ipcArch = lixteen::library::IpcPackageArchetype::QFP_LQFP;

        lixteen::library::IpcFootprintParams ipcP = lixteen::library::MakeDefaultIpcFootprintParams(ipcArch);
        ipcP.custom_name        = fpSpec.name;
        ipcP.pin_count          = fpSpec.pin_count;
        ipcP.pins_horizontal    = pinsHorizontal;
        ipcP.pins_vertical      = pinsVertical;
        if (fpSpec.pitch_mm > 0.05) ipcP.pitch_mm = fpSpec.pitch_mm;
        if (fpSpec.body_width_mm > 0.20) ipcP.body_w_mm = fpSpec.body_width_mm;
        if (fpSpec.body_height_mm > 0.20) ipcP.body_h_mm = fpSpec.body_height_mm;
        if (leadSpanNomMm > 0.20) ipcP.lead_span_nom_mm = leadSpanNomMm;
        else if (ipcArch == lixteen::library::IpcPackageArchetype::QFN_DFN && fpSpec.body_width_mm > 0.20)
            ipcP.lead_span_nom_mm = fpSpec.body_width_mm;
        if (leadSpanYNomMm > 0.20) ipcP.lead_span_y_nom_mm = leadSpanYNomMm;

        if (ipcArch == lixteen::library::IpcPackageArchetype::BGA)
        {
            if (fpSpec.bga_rows >= 2) ipcP.bga_rows = fpSpec.bga_rows;
            if (fpSpec.bga_cols >= 2) ipcP.bga_cols = fpSpec.bga_cols;
            ipcP.bga_perimeter_rows = fpSpec.bga_perimeter_rows;
            ipcP.excluded_balls     = excludedBalls;
            if (fpSpec.ball_diameter_mm > 0.08) ipcP.lead_wid_nom_mm = fpSpec.ball_diameter_mm;
        }
        else
        {
            ipcP.has_exposed_pad = (fpSpec.exposed_pad_w_mm > 0.10 || fpSpec.exposed_pad_h_mm > 0.10);
            if (ipcP.has_exposed_pad)
            {
                ipcP.ep_w_mm          = fpSpec.exposed_pad_w_mm;
                ipcP.ep_h_mm          = fpSpec.exposed_pad_h_mm > 0.10 ? fpSpec.exposed_pad_h_mm : fpSpec.exposed_pad_w_mm;
                ipcP.ep_pad_number    = fpSpec.exposed_pad_number;
                ipcP.thermal_via_rows = fpSpec.thermal_via_rows;
                ipcP.thermal_via_cols = fpSpec.thermal_via_cols;
            }
        }

        const auto ipcOut = lixteen::library::WriteIpc7351FootprintAnd3d(ipcP, prettyDir, usedNick);
        if (ipcOut.ok)
        {
            cw = ipcOut.computed.crtyd_w_mm;
            ch = ipcOut.computed.crtyd_h_mm;
            for (const auto& cp : ipcOut.computed.pads)
            {
                if (cp.paste_only_aperture) continue;
                padInfos.push_back({
                    cp.number, cp.pad_type, cp.shape, cp.x_mm, cp.y_mm, cp.w_mm, cp.h_mm, cp.drill_mm
                });
            }
        }
        else
        {
            (void)lixteen::agent::SynthesizeKiCadFootprintMod(fpSpec, &padInfos, &cw, &ch);
        }
    }
    else
    {
        (void)lixteen::agent::SynthesizeKiCadFootprintMod(fpSpec, &padInfos, &cw, &ch);
    }

    self.SyncAndBroadcastLibraryMutation(usedNick, true, false);
    self.SyncAndBroadcastLibraryMutation(usedNick, false, false);

    nlohmann::json pinsArr = nlohmann::json::array();
    for (const auto& p : pinInfos)
    {
        pinsArr.push_back({
            {"number", p.number},
            {"name", p.name},
            {"electrical_type", p.electrical_type},
            {"offset_x_mm", p.offset_x_mm},
            {"offset_y_mm", p.offset_y_mm},
            {"out_dx", p.out_dx},
            {"out_dy", p.out_dy},
        });
    }
    nlohmann::json padsArr = nlohmann::json::array();
    for (const auto& pd : padInfos)
    {
        padsArr.push_back({
            {"number", pd.number},
            {"pad_type", pd.pad_type},
            {"shape", pd.shape},
            {"x_mm", pd.x_mm},
            {"y_mm", pd.y_mm},
            {"width_mm", pd.width_mm},
            {"height_mm", pd.height_mm},
        });
    }

    self.m_managerFrame->ReCreateTreePrj();
    const nlohmann::json out = {
        {"ok", true},
        {"symbol_id", usedNick + ":" + symSpec.name},
        {"footprint_id", fullFpId},
        {"sym_lib_file", PathToUtf8(symFile)},
        {"fp_pretty_dir", PathToUtf8(prettyDir)},
        {"body_width_mm", bw},
        {"body_height_mm", bh},
        {"courtyard_width_mm", cw},
        {"courtyard_height_mm", ch},
        {"pins", pinsArr},
        {"pads", padsArr},
    };
    return {true, out.dump(), "已在工程本地库生成符号 " + usedNick + ":" + symSpec.name + " 与封装 " + fullFpId};
}

