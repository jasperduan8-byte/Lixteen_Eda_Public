#include "lixteen/sim/ngspice_runner.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <clocale>
#include <cmath>
#include <fstream>
#include <mutex>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cstdlib>
#include <dlfcn.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

namespace lixteen::sim
{
namespace
{

constexpr double kPi = 3.14159265358979323846;

// Minimal binary-compatible subset of ngspice/sharedspice.h (ngspice 40–46)
struct NgComplexC
{
    double cx_real;
    double cx_imag;
};

struct NgVectorInfoC
{
    char*       v_name;
    int         v_type;
    short       v_flags;
    double*     v_realdata;
    NgComplexC* v_compdata;
    int         v_length;
};

using FnSendChar        = int (*)(char*, int, void*);
using FnSendStat        = int (*)(char*, int, void*);
using FnControlledExit  = int (*)(int, bool, bool, int, void*);
using FnSendData        = int (*)(void*, int, int, void*);
using FnSendInitData    = int (*)(void*, int, void*);
using FnBGThreadRunning = int (*)(bool, int, void*);

using FnNgSpiceInit    = int (*)(FnSendChar, FnSendStat, FnControlledExit, FnSendData, FnSendInitData, FnBGThreadRunning, void*);
using FnNgSpiceCirc    = int (*)(char**);
using FnNgSpiceCommand = int (*)(char*);
using FnNgGetVecInfo   = NgVectorInfoC* (*)(char*);
using FnNgSpiceCurPlot = char* (*)(void);
using FnNgSpiceAllVecs = char** (*)(char*);

struct NgspiceCaptureCtx
{
    std::vector<std::string> lines;
    bool                     exit_requested = false;
    int                      exit_status    = 0;
};

int CbSendChar(char* msg, int /*id*/, void* user)
{
    if (msg && user)
    {
        auto* ctx = static_cast<NgspiceCaptureCtx*>(user);
        if (ctx->lines.size() < 4000)
        {
            ctx->lines.emplace_back(msg);
        }
    }
    return 0;
}

int CbSendStat(char* /*msg*/, int /*id*/, void* /*user*/)
{
    return 0;
}

int CbControlledExit(int status, bool /*immediate*/, bool /*quit*/, int /*id*/, void* user)
{
    if (user)
    {
        auto* ctx           = static_cast<NgspiceCaptureCtx*>(user);
        ctx->exit_requested = true;
        ctx->exit_status    = status;
    }
    return status;
}

int CbSendData(void* /*all*/, int /*count*/, int /*id*/, void* /*user*/)
{
    return 0;
}

int CbSendInitData(void* /*all*/, int /*id*/, void* /*user*/)
{
    return 0;
}

int CbBGThreadRunning(bool /*running*/, int /*id*/, void* /*user*/)
{
    return 0;
}

class ScopedCLocale
{
public:
    ScopedCLocale()
    {
        const char* prev = std::setlocale(LC_NUMERIC, nullptr);
        if (prev) m_prev = prev;
        std::setlocale(LC_NUMERIC, "C");
    }
    ~ScopedCLocale()
    {
        if (!m_prev.empty())
        {
            std::setlocale(LC_NUMERIC, m_prev.c_str());
        }
    }

private:
    std::string m_prev;
};

struct NgspiceDllState
{
    std::mutex       mtx;
    bool             initialized = false;
    bool             loaded      = false;
    std::string      dll_path;
    NgspiceCaptureCtx* active_ctx = nullptr;
#ifdef _WIN32
    HMODULE          hmod = nullptr;
#else
    void*            dl_handle = nullptr;
#endif
    FnNgSpiceInit    pInit    = nullptr;
    FnNgSpiceCirc    pCirc    = nullptr;
    FnNgSpiceCommand pCmd     = nullptr;
    FnNgGetVecInfo   pVecInfo = nullptr;
    FnNgSpiceCurPlot pCurPlot = nullptr;
    FnNgSpiceAllVecs pAllVecs = nullptr;

    static int StaticSendChar(char* msg, int id, void* user)
    {
        auto* self = static_cast<NgspiceDllState*>(user);
        if (self && self->active_ctx) return CbSendChar(msg, id, self->active_ctx);
        return 0;
    }
    static int StaticControlledExit(int status, bool imm, bool quit, int id, void* user)
    {
        auto* self = static_cast<NgspiceDllState*>(user);
        if (self && self->active_ctx) return CbControlledExit(status, imm, quit, id, self->active_ctx);
        return status;
    }

    bool EnsureLoaded(std::string& errOut)
    {
        if (loaded) return true;
#ifdef _WIN32
        std::vector<std::filesystem::path> candidates;
        wchar_t exeBuf[2048]{};
        const DWORD exeLen = ::GetModuleFileNameW(nullptr, exeBuf, 2047);
        if (exeLen > 0)
        {
            const std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
            candidates.push_back(exeDir / L"ngspice.dll");
            candidates.push_back(exeDir.parent_path() / L"bin" / L"ngspice.dll");
            candidates.push_back(exeDir.parent_path() / L"vcpkg_installed" / L"x64-windows" / L"bin" / L"ngspice.dll");
            candidates.push_back(exeDir.parent_path() / L"x64-Release" / L"vcpkg_installed" / L"x64-windows" / L"bin" / L"ngspice.dll");
            candidates.push_back(exeDir.parent_path().parent_path() / L"x64-Release" / L"vcpkg_installed" / L"x64-windows" / L"bin" / L"ngspice.dll");
            candidates.push_back(exeDir / L".." / L".." / L".local" / L"build" / L"x64-Release" / L"vcpkg_installed" / L"x64-windows" / L"bin" / L"ngspice.dll");
        }
        candidates.push_back(std::filesystem::path(L"ngspice.dll"));

        std::error_code ec;
        for (const auto& c : candidates)
        {
            if (c != L"ngspice.dll" && !std::filesystem::exists(c, ec))
            {
                continue;
            }
            HMODULE hm = nullptr;
            if (c == L"ngspice.dll")
            {
                // Never search CWD for a bare DLL name: restrict to app directory and System32.
                hm = ::LoadLibraryExW(c.c_str(), nullptr,
                                      LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            }
            else
            {
                hm = ::LoadLibraryExW(c.c_str(), nullptr,
                                      LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                if (!hm)
                {
                    hm = ::LoadLibraryExW(c.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
                }
            }
            if (hm)
            {
                hmod = hm;
                wchar_t loadedBuf[2048]{};
                ::GetModuleFileNameW(hm, loadedBuf, 2047);
                const std::filesystem::path lp(loadedBuf);
                const auto u8 = lp.u8string();
                dll_path.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
                break;
            }
        }
        if (!hmod)
        {
            errOut = "Unable to locate or load ngspice.dll";
            return false;
        }
        pInit    = reinterpret_cast<FnNgSpiceInit>(::GetProcAddress(hmod, "ngSpice_Init"));
        pCirc    = reinterpret_cast<FnNgSpiceCirc>(::GetProcAddress(hmod, "ngSpice_Circ"));
        pCmd     = reinterpret_cast<FnNgSpiceCommand>(::GetProcAddress(hmod, "ngSpice_Command"));
        pVecInfo = reinterpret_cast<FnNgGetVecInfo>(::GetProcAddress(hmod, "ngGet_Vec_Info"));
        pCurPlot = reinterpret_cast<FnNgSpiceCurPlot>(::GetProcAddress(hmod, "ngSpice_CurPlot"));
        pAllVecs = reinterpret_cast<FnNgSpiceAllVecs>(::GetProcAddress(hmod, "ngSpice_AllVecs"));
        if (!pInit || !pCirc || !pCmd || !pVecInfo)
        {
            errOut = "Loaded ngspice.dll is missing required sharedspice exports";
            return false;
        }
        if (!initialized)
        {
            ScopedCLocale cloc;
            pInit(&StaticSendChar, &CbSendStat, &StaticControlledExit,
                  &CbSendData, &CbSendInitData, &CbBGThreadRunning, this);
            initialized = true;
        }
        loaded = true;
        return true;
#else
        std::vector<std::string> candidates;
        if (const char* envLib = std::getenv("LIXTEEN_NGSPICE_LIB"); envLib && *envLib)
        {
            candidates.emplace_back(envLib);
        }
#if defined(__APPLE__)
        {
            uint32_t bufSz = 4096;
            std::string exeBuf(bufSz, '\0');
            if (_NSGetExecutablePath(exeBuf.data(), &bufSz) == 0)
            {
                std::error_code ec;
                const auto exeDir = std::filesystem::weakly_canonical(std::filesystem::path(exeBuf.c_str()), ec).parent_path();
                if (!exeDir.empty())
                {
                    candidates.emplace_back((exeDir / "lib" / "libngspice.0.dylib").string());
                    candidates.emplace_back((exeDir / "lib" / "libngspice.dylib").string());
                    candidates.emplace_back((exeDir / "libngspice.0.dylib").string());
                }
            }
        }
        candidates.emplace_back("@executable_path/lib/libngspice.0.dylib");
        candidates.emplace_back("@executable_path/../Frameworks/libngspice.0.dylib");
        candidates.emplace_back("@executable_path/../Frameworks/libngspice.dylib");
        candidates.emplace_back("/opt/homebrew/lib/libngspice.0.dylib");
        candidates.emplace_back("/opt/homebrew/lib/libngspice.dylib");
        candidates.emplace_back("/usr/local/lib/libngspice.0.dylib");
        candidates.emplace_back("/usr/local/lib/libngspice.dylib");
        candidates.emplace_back("libngspice.0.dylib");
        candidates.emplace_back("libngspice.dylib");
#else
        candidates.emplace_back("libngspice.so.0");
        candidates.emplace_back("libngspice.so");
        candidates.emplace_back("/usr/lib/x86_64-linux-gnu/libngspice.so.0");
        candidates.emplace_back("/usr/lib/aarch64-linux-gnu/libngspice.so.0");
        candidates.emplace_back("/usr/local/lib/libngspice.so.0");
#endif
        for (const auto& c : candidates)
        {
            void* handle = ::dlopen(c.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (handle)
            {
                dl_handle = handle;
                dll_path  = c;
                break;
            }
        }
        if (!dl_handle)
        {
            errOut = "Unable to locate or load libngspice shared library (install libngspice0 / brew install ngspice)";
            return false;
        }
        pInit    = reinterpret_cast<FnNgSpiceInit>(::dlsym(dl_handle, "ngSpice_Init"));
        pCirc    = reinterpret_cast<FnNgSpiceCirc>(::dlsym(dl_handle, "ngSpice_Circ"));
        pCmd     = reinterpret_cast<FnNgSpiceCommand>(::dlsym(dl_handle, "ngSpice_Command"));
        pVecInfo = reinterpret_cast<FnNgGetVecInfo>(::dlsym(dl_handle, "ngGet_Vec_Info"));
        pCurPlot = reinterpret_cast<FnNgSpiceCurPlot>(::dlsym(dl_handle, "ngSpice_CurPlot"));
        pAllVecs = reinterpret_cast<FnNgSpiceAllVecs>(::dlsym(dl_handle, "ngSpice_AllVecs"));
        if (!pInit || !pCirc || !pCmd || !pVecInfo)
        {
            errOut = "Loaded libngspice is missing required sharedspice exports";
            return false;
        }
        if (!initialized)
        {
            ScopedCLocale cloc;
            pInit(&StaticSendChar, &CbSendStat, &StaticControlledExit,
                  &CbSendData, &CbSendInitData, &CbBGThreadRunning, this);
            initialized = true;
        }
        loaded = true;
        return true;
#endif
    }
};

NgspiceDllState& GlobalNgspiceState()
{
    static NgspiceDllState s;
    return s;
}

using lixteen::util::ToLowerAscii;
inline std::string TrimStr(std::string_view sv) { return lixteen::util::TrimAscii(sv); }

bool ParseSpiceScaledDouble(std::string_view tok, double& outVal)
{
    std::string s = TrimStr(tok);
    if (s.empty()) return false;
    // Strip trailing units like "V", "A", "s", "F", "H"
    std::size_t numEnd = 0;
    try
    {
        outVal = std::stod(s, &numEnd);
    }
    catch (...)
    {
        return false;
    }
    std::string suf = ToLowerAscii(s.substr(numEnd));
    if (suf.empty()) return true;
    if (suf.rfind("meg", 0) == 0) { outVal *= 1e6; return true; }
    switch (suf[0])
    {
    case 't': outVal *= 1e12; break;
    case 'g': outVal *= 1e9;  break;
    case 'k': outVal *= 1e3;  break;
    case 'm': outVal *= 1e-3; break;
    case 'u': outVal *= 1e-6; break;
    case 'n': outVal *= 1e-9; break;
    case 'p': outVal *= 1e-12; break;
    case 'f': outVal *= 1e-15; break;
    default: break;
    }
    return true;
}

}  // namespace

bool IsNgspiceAvailable(std::string* outDllPath)
{
    auto& state = GlobalNgspiceState();
    std::lock_guard<std::mutex> lk(state.mtx);
    std::string err;
    const bool ok = state.EnsureLoaded(err);
    if (ok && outDllPath) *outDllPath = state.dll_path;
    return ok;
}

NgspiceRunResult RunNgspiceNetlist(const std::string&              netlist_text,
                                   const std::vector<std::string>& commands,
                                   const std::vector<std::string>& vector_names)
{
    const auto t0 = std::chrono::steady_clock::now();
    NgspiceRunResult res;

    auto& state = GlobalNgspiceState();
    std::lock_guard<std::mutex> lk(state.mtx);
    if (!state.EnsureLoaded(res.error))
    {
        return res;
    }
    res.dll_path = state.dll_path;

    ScopedCLocale cloc;
    NgspiceCaptureCtx ctx;
    state.active_ctx = &ctx;

    auto runCmd = [&](const std::string& cmd) -> int
    {
        std::string mutableCmd = cmd;
        return state.pCmd(mutableCmd.data());
    };

    runCmd("destroy all");
    runCmd("remcirc");
    runCmd("set noaskquit");
    runCmd("set nomoremode");

    // Split netlist into null-terminated char* line array
    std::vector<std::string> lineStorage;
    {
        std::istringstream iss(netlist_text);
        std::string line;
        while (std::getline(iss, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lineStorage.push_back(std::move(line));
        }
    }
    if (lineStorage.empty())
    {
        state.active_ctx = nullptr;
        res.error = "Empty SPICE netlist";
        return res;
    }
    std::vector<char*> circPtrs;
    circPtrs.reserve(lineStorage.size() + 1);
    for (auto& s : lineStorage)
    {
        circPtrs.push_back(s.data());
    }
    circPtrs.push_back(nullptr);

    const int circRc = state.pCirc(circPtrs.data());
    if (circRc != 0 || ctx.exit_requested)
    {
        res.stdout_lines = ctx.lines;
        res.error        = "ngSpice_Circ failed with code " + std::to_string(circRc);
        state.active_ctx = nullptr;
        return res;
    }

    bool cmdOk = true;
    for (const auto& cmd : commands)
    {
        const int rc = runCmd(cmd);
        if (rc != 0 || ctx.exit_requested)
        {
            cmdOk     = false;
            res.error = "ngSpice_Command('" + cmd + "') returned " + std::to_string(rc);
            break;
        }
    }

    // Collect requested vectors (plus default scale vector 'time' or 'frequency')
    auto fetchVec = [&](const std::string& name) -> bool
    {
        std::string nm = name;
        NgVectorInfoC* vi = state.pVecInfo(nm.data());
        if (!vi)
        {
            std::string low = ToLowerAscii(nm);
            vi = state.pVecInfo(low.data());
        }
        if (!vi && nm.size() > 2 && (nm[0] == 'v' || nm[0] == 'V') && nm[1] == '(' && nm.back() == ')')
        {
            std::string inner = ToLowerAscii(nm.substr(2, nm.size() - 3));
            vi = state.pVecInfo(inner.data());
        }
        if (!vi || vi->v_length <= 0)
        {
            return false;
        }
        NgspiceVectorData vd;
        vd.name = name;
        if (vi->v_compdata != nullptr)
        {
            vd.is_complex = true;
            vd.complex_values.reserve(static_cast<std::size_t>(vi->v_length));
            vd.real_values.reserve(static_cast<std::size_t>(vi->v_length));
            for (int i = 0; i < vi->v_length; ++i)
            {
                vd.complex_values.emplace_back(vi->v_compdata[i].cx_real, vi->v_compdata[i].cx_imag);
                vd.real_values.push_back(vi->v_compdata[i].cx_real);
            }
        }
        else if (vi->v_realdata != nullptr)
        {
            vd.is_complex = false;
            vd.real_values.assign(vi->v_realdata, vi->v_realdata + vi->v_length);
        }
        else
        {
            return false;
        }
        res.vectors[name] = std::move(vd);
        return true;
    };

    if (cmdOk)
    {
        for (const auto& vn : vector_names)
        {
            (void)fetchVec(vn);
        }
        // Extract version hint from ngspice startup lines if present
        for (const auto& ln : ctx.lines)
        {
            if (ln.find("ngspice-") != std::string::npos)
            {
                res.ngspice_version = TrimStr(ln);
                break;
            }
        }
        if (res.ngspice_version.empty()) res.ngspice_version = "ngspice-shared";
        res.ok = !res.vectors.empty();
        if (!res.ok && res.error.empty())
        {
            res.error = "ngspice simulation produced no requested vectors";
        }
    }

    res.stdout_lines = std::move(ctx.lines);
    state.active_ctx = nullptr;
    res.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

// ============================================================================
// Touchstone (.s1p / .s2p / .s4p) S-Parameter Parser
// ============================================================================

std::complex<double> TouchstoneData::SampleS(int row, int col, double f_hz) const
{
    if (!ok || freqs_hz.empty() || row < 0 || row >= num_ports || col < 0 || col >= num_ports)
    {
        return {0.0, 0.0};
    }
    const std::size_t idx = static_cast<std::size_t>(row * num_ports + col);
    if (f_hz <= freqs_hz.front()) return s_params.front()[idx];
    if (f_hz >= freqs_hz.back()) return s_params.back()[idx];

    const auto it = std::lower_bound(freqs_hz.begin(), freqs_hz.end(), f_hz);
    const std::size_t hi = static_cast<std::size_t>(it - freqs_hz.begin());
    const std::size_t lo = (hi > 0) ? (hi - 1) : 0;
    const double df = std::max(1e-12, freqs_hz[hi] - freqs_hz[lo]);
    const double u  = std::clamp((f_hz - freqs_hz[lo]) / df, 0.0, 1.0);
    return s_params[lo][idx] * (1.0 - u) + s_params[hi][idx] * u;
}

TouchstoneData ParseTouchstoneText(std::string_view text, int port_hint)
{
    TouchstoneData td;
    td.num_ports = std::clamp(port_hint, 1, 8);
    double freqScale = 1e9;  // default GHz per Touchstone spec

    std::vector<double> numericTokens;
    std::istringstream iss{std::string(text)};
    std::string line;
    while (std::getline(iss, line))
    {
        const std::size_t bang = line.find('!');
        if (bang != std::string::npos) line.erase(bang);
        line = TrimStr(line);
        if (line.empty()) continue;

        if (line[0] == '#')
        {
            std::istringstream hss(line.substr(1));
            std::string tok;
            bool expectR = false;
            while (hss >> tok)
            {
                const std::string low = ToLowerAscii(tok);
                if (expectR)
                {
                    try { td.ref_ohms = std::stod(tok); } catch (...) {}
                    expectR = false;
                    continue;
                }
                if (low == "hz")       freqScale = 1.0;
                else if (low == "khz") freqScale = 1e3;
                else if (low == "mhz") freqScale = 1e6;
                else if (low == "ghz") freqScale = 1e9;
                else if (low == "ri")  td.format = "RI";
                else if (low == "ma")  td.format = "MA";
                else if (low == "db")  td.format = "DB";
                else if (low == "r")   expectR = true;
            }
            continue;
        }
        if (line[0] == '[') continue;  // Touchstone 2.0 keyword line

        std::istringstream dss(line);
        double val = 0.0;
        while (dss >> val)
        {
            numericTokens.push_back(val);
        }
    }

    const int n = td.num_ports;
    const std::size_t rowWidth = 1u + static_cast<std::size_t>(2 * n * n);
    if (numericTokens.size() < rowWidth)
    {
        td.error = "Touchstone data has fewer numbers than required for " + std::to_string(n) + "-port network";
        return td;
    }

    auto decodePair = [&](double a, double b) -> std::complex<double>
    {
        if (td.format == "MA")
        {
            const double rad = b * (kPi / 180.0);
            return {a * std::cos(rad), a * std::sin(rad)};
        }
        if (td.format == "DB")
        {
            const double mag = std::pow(10.0, a / 20.0);
            const double rad = b * (kPi / 180.0);
            return {mag * std::cos(rad), mag * std::sin(rad)};
        }
        return {a, b};
    };

    const std::size_t numFreqs = numericTokens.size() / rowWidth;
    td.freqs_hz.reserve(numFreqs);
    td.s_params.reserve(numFreqs);

    for (std::size_t fi = 0; fi < numFreqs; ++fi)
    {
        const std::size_t base = fi * rowWidth;
        td.freqs_hz.push_back(numericTokens[base] * freqScale);
        std::vector<std::complex<double>> mat(static_cast<std::size_t>(n * n));
        if (n == 2)
        {
            // Touchstone 2-port standard order: S11 S21 S12 S22!
            mat[0] = decodePair(numericTokens[base + 1], numericTokens[base + 2]);  // S11
            mat[2] = decodePair(numericTokens[base + 3], numericTokens[base + 4]);  // S21
            mat[1] = decodePair(numericTokens[base + 5], numericTokens[base + 6]);  // S12
            mat[3] = decodePair(numericTokens[base + 7], numericTokens[base + 8]);  // S22
        }
        else
        {
            // 1-port, 3-port, 4-port+: row-major S11 S12 ... S1N, S21 ...
            for (int r = 0; r < n; ++r)
            {
                for (int c = 0; c < n; ++c)
                {
                    const std::size_t k = base + 1u + static_cast<std::size_t>(2 * (r * n + c));
                    mat[static_cast<std::size_t>(r * n + c)] = decodePair(numericTokens[k], numericTokens[k + 1]);
                }
            }
        }
        td.s_params.push_back(std::move(mat));
    }

    td.ok = !td.freqs_hz.empty();
    return td;
}

TouchstoneData ParseTouchstoneFile(const std::filesystem::path& path)
{
    TouchstoneData td;
    std::ifstream ifs(path);
    if (!ifs)
    {
        td.error = "Unable to open Touchstone file";
        return td;
    }
    int portHint = 2;
    const std::string ext = ToLowerAscii(path.extension().string());
    if (ext.size() == 4 && ext[0] == '.' && ext[1] == 's' && ext[3] == 'p' && std::isdigit(static_cast<unsigned char>(ext[2])))
    {
        portHint = ext[2] - '0';
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return ParseTouchstoneText(oss.str(), portHint);
}

// ============================================================================
// IBIS (.ibs) Buffer Model Parser
// ============================================================================

IbisModelSummary ParseIbisText(std::string_view text, std::string_view preferred_model)
{
    IbisModelSummary m;
    const std::string prefLow = ToLowerAscii(preferred_model);

    std::string section;
    std::string currentModel;
    bool        inSelectedModel = preferred_model.empty();
    bool        foundAnyModel   = false;
    std::vector<std::pair<double, double>> pullupIv;
    std::vector<std::pair<double, double>> pulldownIv;

    std::istringstream iss{std::string(text)};
    std::string rawLine;
    while (std::getline(iss, rawLine))
    {
        const std::size_t pipe = rawLine.find('|');
        if (pipe != std::string::npos) rawLine.erase(pipe);
        const std::string line = TrimStr(rawLine);
        if (line.empty()) continue;

        if (line[0] == '[')
        {
            const std::size_t rb = line.find(']');
            if (rb != std::string::npos)
            {
                const std::string key = ToLowerAscii(TrimStr(line.substr(1, rb - 1)));
                const std::string arg = TrimStr(line.substr(rb + 1));
                section = key;
                if (key == "component" && m.component_name.empty())
                {
                    m.component_name = arg;
                }
                else if (key == "model")
                {
                    currentModel = arg;
                    if (prefLow.empty() && !foundAnyModel)
                    {
                        inSelectedModel = true;
                        foundAnyModel   = true;
                        m.model_name    = currentModel;
                    }
                    else if (!prefLow.empty() && ToLowerAscii(currentModel) == prefLow)
                    {
                        inSelectedModel = true;
                        foundAnyModel   = true;
                        m.model_name    = currentModel;
                        pullupIv.clear();
                        pulldownIv.clear();
                        m.rising_vt.clear();
                        m.falling_vt.clear();
                    }
                    else
                    {
                        inSelectedModel = false;
                    }
                }
            }
            continue;
        }

        if (!inSelectedModel) continue;

        if (section == "model")
        {
            const std::string low = ToLowerAscii(line);
            if (low.rfind("model_type", 0) == 0)
            {
                m.model_type = TrimStr(line.substr(10));
            }
            else if (low.rfind("c_comp", 0) == 0)
            {
                std::istringstream ls(line.substr(6));
                std::string tok;
                if (ls >> tok)
                {
                    double v = 0.0;
                    if (ParseSpiceScaledDouble(tok, v) && v > 0.0) m.c_comp_f = v;
                }
            }
            else if (low.rfind("vmeas", 0) == 0)
            {
                const std::size_t eq = line.find('=');
                double v = 0.0;
                if (eq != std::string::npos && ParseSpiceScaledDouble(line.substr(eq + 1), v) && v > 0.0)
                {
                    m.v_meas = v;
                }
            }
        }
        else if (section == "voltage range")
        {
            std::istringstream ls(line);
            std::string tok;
            double v = 0.0;
            if ((ls >> tok) && ParseSpiceScaledDouble(tok, v) && v > 0.5 && v < 15.0)
            {
                m.v_supply = v;
                if (m.v_meas <= 0.0) m.v_meas = 0.5 * v;
            }
        }
        else if (section == "ramp")
        {
            const std::string low = ToLowerAscii(line);
            const std::size_t slash = line.find('/');
            if (slash != std::string::npos && (low.rfind("dv/dt_r", 0) == 0 || low.rfind("dv/dt_f", 0) == 0))
            {
                std::istringstream ls(line.substr(7));
                std::string expr;
                if (ls >> expr)
                {
                    const std::size_t sl = expr.find('/');
                    if (sl != std::string::npos)
                    {
                        double dv = 0.0, dt = 0.0;
                        if (ParseSpiceScaledDouble(expr.substr(0, sl), dv) &&
                            ParseSpiceScaledDouble(expr.substr(sl + 1), dt) &&
                            dv > 1e-3 && dt > 1e-13)
                        {
                            // IBIS [Ramp] is 20%-80% dV/dt; scale to full 10%-90% transition
                            const double tr = dt * (0.8 * m.v_supply / std::max(0.1, dv));
                            if (low.rfind("dv/dt_r", 0) == 0) m.rise_time_s = std::clamp(tr, 20e-12, 20e-9);
                            else m.fall_time_s = std::clamp(tr, 20e-12, 20e-9);
                        }
                    }
                }
            }
        }
        else if (section == "pullup" || section == "pulldown")
        {
            std::istringstream ls(line);
            std::string t1, t2;
            double v = 0.0, cur = 0.0;
            if ((ls >> t1 >> t2) && ParseSpiceScaledDouble(t1, v) && ParseSpiceScaledDouble(t2, cur))
            {
                if (section == "pullup") pullupIv.emplace_back(v, cur);
                else pulldownIv.emplace_back(v, cur);
            }
        }
        else if (section == "rising waveform" || section == "falling waveform")
        {
            std::istringstream ls(line);
            std::string t1, t2;
            double t = 0.0, v = 0.0;
            if ((ls >> t1 >> t2) && ParseSpiceScaledDouble(t1, t) && ParseSpiceScaledDouble(t2, v))
            {
                if (section == "rising waveform") m.rising_vt.emplace_back(t, v);
                else m.falling_vt.emplace_back(t, v);
            }
        }
    }

    auto estimateRFromIv = [](const std::vector<std::pair<double, double>>& iv) -> double
    {
        if (iv.size() < 2) return 0.0;
        // Find slope dV/dI around 0..1V linear region
        double v0 = 0.0, i0 = 0.0, v1 = 0.0, i1 = 0.0;
        bool has0 = false, has1 = false;
        for (const auto& [v, cur] : iv)
        {
            if (std::abs(v) < 0.05) { v0 = v; i0 = cur; has0 = true; }
            if (v >= 0.45 && v <= 1.2 && !has1) { v1 = v; i1 = cur; has1 = true; }
        }
        if (has0 && has1 && std::abs(i1 - i0) > 1e-4)
        {
            return std::clamp(std::abs((v1 - v0) / (i1 - i0)), 5.0, 200.0);
        }
        return 0.0;
    };

    const double rPu = estimateRFromIv(pullupIv);
    const double rPd = estimateRFromIv(pulldownIv);
    if (rPu > 0.0) m.r_out_rise_ohm = rPu;
    if (rPd > 0.0) m.r_out_fall_ohm = rPd;

    m.ok = foundAnyModel || !m.rising_vt.empty() || !pullupIv.empty() || !pulldownIv.empty();
    if (!m.ok)
    {
        m.error = "No valid [Model] section found in IBIS file";
    }
    return m;
}

IbisModelSummary ParseIbisFile(const std::filesystem::path& path, std::string_view preferred_model)
{
    IbisModelSummary m;
    std::ifstream ifs(path);
    if (!ifs)
    {
        m.error = "Unable to open IBIS file";
        return m;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return ParseIbisText(oss.str(), preferred_model);
}

}  // namespace lixteen::sim
