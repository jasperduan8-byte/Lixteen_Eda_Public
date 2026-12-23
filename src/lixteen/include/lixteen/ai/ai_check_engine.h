#pragma once

#include "lixteen/ai/design_evidence.h"
#include "lixteen/workbench/messages_model.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lixteen::ai
{

/// Supported AI LLM HTTP API dialects / Subscription CLI modes.
enum class AiProviderKind
{
    GoogleGemini,
    AntigravityDesktop,
    CodexCli,
    DeepSeek,
    OpenAiCompatible,
    AnthropicClaude,
};

/// User-configurable AI endpoint settings (secret API key is stored separately
/// in the OS credential vault, never in plain config files).
struct AiEndpointConfig
{
    AiProviderKind provider            = AiProviderKind::GoogleGemini;
    std::string    base_url;
    std::string    model;
    std::string    custom_prompt;
    std::string    reasoning_effort    = "high";  ///< low | medium | high | xhigh | max | ultra | persistent
    bool           autonomous_mode     = true;    ///< Zero-nagging continuous execution ([连续] mode default true)
    int            timeout_seconds     = 180;
    int            max_tool_rounds     = 0;       ///< 0 = unlimited rounds in autonomous mode
    bool           enable_external_mcp = false;   ///< Default false on fresh API-only config; auto-enabled when binding Antigravity/Codex
    std::string    antigravity_desktop_exe;       ///< Optional user-specified Antigravity.exe path (non-secret)
    std::string    antigravity_cli_exe;           ///< Optional user-specified agy.exe / agy.cmd path (non-secret)
    std::string    codex_cli_exe;                 ///< Optional user-specified codex.exe / codex.cmd path (non-secret)
    bool           auto_route_by_complexity = true;
    std::string    agy_complex_model        = "gemini-4-carbon";
    std::string    agy_complex_effort       = "high";
    std::string    agy_simple_model         = "gemini-4-hydrogen";
    std::string    agy_simple_effort        = "low";
    std::string    codex_complex_model      = "gpt-6.3-astra";
    std::string    codex_complex_effort     = "high";
    std::string    codex_simple_model       = "gpt-6.2-sol";
    std::string    codex_simple_effort      = "low";
    std::string    direct_complex_model     = "gemini-4-carbon";
    std::string    direct_complex_effort    = "high";
    std::string    direct_simple_model      = "gemini-4-hydrogen";
    std::string    direct_simple_effort     = "low";
    std::vector<std::string> reference_sources;
    bool           enable_web_search        = true;
    /// When false (default), external agy/Codex CLIs run with their sandbox / terminal
    /// restrictions enabled instead of `--dangerously-*` approval bypass flags, so prompt
    /// injection through project or web content cannot escalate to unrestricted shell access.
    bool           allow_unrestricted_cli_autonomy = false;
    /// When false (default), AI-initiated local file reads outside reference_sources require
    /// explicit user approval; when true the model may read any local file without asking.
    bool           ai_file_read_trust_all = false;
};

/// Availability status of a provider's API credential stored in Windows Credential Manager.
enum class ModelApiKeyStatus
{
    NotStored = 0,
    Enabled,
    Disabled,
};

/// Non-secret metadata descriptor for one stored provider API credential entry.
/// Note: API keys are shared at the provider level (one key covers all models under that provider);
/// `model` is kept as "*" for backward compatibility with legacy callers.
struct ModelApiKeyInfo
{
    AiProviderKind provider = AiProviderKind::GoogleGemini;
    std::string    model;
    bool           enabled = true;
    std::string    updated_at_local;
};

/// Exact canvas jump target used when clicking an AI review finding in the bottom panel.
struct CanvasJumpTarget
{
    std::string document_path;
    std::string item_uuid;
    std::string ref_des;
    std::string pin_number;
    std::string net_name;
    double      x_mm = 0.0;
    double      y_mm = 0.0;
};

/// Coverage status reported for each of the 22 canonical review rules.
struct RuleCoverageItem
{
    std::string rule_id;
    std::string status;  ///< reviewed | suspected | insufficient_evidence | not_applicable
    std::string note;
};

/// Structured AI schematic/PCB review issue linked to in-memory design evidence.
struct AiCheckFinding
{
    std::string      id;
    std::string      rule_id;
    std::string      category;
    std::string      severity;
    std::string      confidence;
    std::string      title;
    std::string      summary;
    std::string      evidence;
    std::string      suggestion;
    CanvasJumpTarget jump_target;
};

/// Complete result of one tool-calling AI design review session.
struct AiReviewSessionResult
{
    bool        ok              = false;
    bool        cancelled       = false;
    int         http_status     = 0;
    int         tool_call_count = 0;
    int         rounds_used     = 0;
    std::string spec_version;
    std::string overview_summary;
    std::string error_message;

    std::vector<RuleCoverageItem>                    rule_coverage;
    std::vector<AiCheckFinding>                      findings;
    std::vector<lixteen::workbench::DiagnosticEntry> diagnostic_entries;
};

struct AiHttpRequest
{
    std::string                                     url;
    std::string                                     method = "POST";
    std::vector<std::pair<std::string, std::string>> headers;
    std::string                                     body;
    int                                             timeout_seconds = 90;
    std::function<void(std::string_view)>           on_stream_chunk;
    /// SSRF guard for model-chosen URLs: every connection (including each redirect hop) must
    /// resolve to a public IP; loopback / private / link-local targets are refused unless
    /// allow_trusted_internal_hosts is true and the connected IP matches a user-trusted server.
    bool                                            public_internet_only = false;
    bool                                            allow_trusted_internal_hosts = false;
};

struct AiHttpResponse
{
    bool        transport_ok = false;
    bool        cancelled    = false;
    int         status_code  = 0;
    std::string body;
    std::string error_message;
};

using AiHttpTransport =
    std::function<AiHttpResponse(const AiHttpRequest&, const std::atomic<bool>*)>;
using AiProgressCallback = std::function<void(int round, std::string_view status_text)>;

/// Returns built-in provider endpoint presets
/// (GoogleGemini, AntigravityDesktop, DeepSeek, OpenAI-compatible, Claude, CodexCli).
std::vector<AiEndpointConfig> DefaultEndpointPresets();

/// Returns a display name for an AI provider dialect.
std::string_view ProviderName(AiProviderKind provider) noexcept;

/// Normalizes reasoning effort for the given model (`low`, `medium`, `high`, or `xhigh` for neon/hydrogen).
std::string NormalizeReasoningEffort(std::string_view effort, std::string_view model);

/// Returns true when the endpoint uses Google Gemini 3/4 semantics (OpenAI compat + thought_signature / effort).
bool IsGeminiProviderOrModel(AiProviderKind provider, std::string_view model);

/// Returns true when the endpoint/model uses OpenAI official reasoning effort naming
/// (`Low`, `Medium`, `High`, `Extra High / XHigh`, `Max`, `Ultra`, `Persistent`).
bool IsOpenAiOrCodexModel(AiProviderKind provider, std::string_view model);

enum class AiTaskComplexity
{
    Simple,
    Complex
};

struct ResolvedAiTaskRoute
{
    AiTaskComplexity complexity = AiTaskComplexity::Complex;
    std::string      effective_model;
    std::string      effective_effort;
    std::string      route_summary_zh;
    bool             auto_routed = false;
};

/// Maps legacy tier aliases (`pro`, `flash`, `flash_lite`, `auto`, empty) and display strings to canonical model slugs.
std::string NormalizeAntigravityModelSlug(std::string_view model_or_tier);

/// Normalizes Antigravity CLI `--effort` values per model (`carbon` caps at `high`; `orchestrator` omits `--effort`).
std::string NormalizeAntigravityCliEffort(std::string_view effort, std::string_view model_slug);

/// Formats a user-facing Subscription Plan & Speed label (`套餐与速率`) for any Antigravity model/tier string.
std::string FormatAntigravityPlanAndSpeedLabel(std::string_view model_or_tier, bool compact = false);

/// Maps Codex CLI aliases (`fast`, `mini`, `auto`, empty) and display strings to canonical OpenAI Codex model slugs.
std::string NormalizeCodexModelSlug(std::string_view model_or_tier);

/// Returns the ordered official OpenAI reasoning effort slugs supported by a Codex/OpenAI model
/// (sourced dynamically from `~/.codex/models_cache.json` when available, with model-aware fallbacks).
std::vector<std::string> SupportedCodexReasoningEfforts(std::string_view model_slug = {});

/// Formats an OpenAI reasoning effort slug using OpenAI's official naming
/// (`Low`, `Medium`, `High`, `XHigh` / `Extra High (xhigh)`, `Max`, `Ultra`, `Persistent`).
std::string FormatOpenAiEffortLabel(std::string_view effort, bool compact = true);

/// Normalizes Codex CLI `model_reasoning_effort` across OpenAI's full ladder
/// (`low`, `medium`, `high`, `xhigh`, `max`, `ultra`, `persistent`), clamping cleanly to the model's ceiling.
std::string NormalizeCodexCliEffort(std::string_view effort, std::string_view model_slug = {});

/// Formats a user-facing Subscription Plan & Speed label (`套餐与速率`) for OpenAI Codex CLI.
std::string FormatCodexPlanAndSpeedLabel(std::string_view model_or_tier, bool compact = false);

/// Classifies an engineering prompt (or ERC/DRC review request) into Simple vs Complex routing tier.
AiTaskComplexity ClassifyHardwarePromptComplexity(std::string_view prompt, bool is_design_review = false);

/// Resolves the effective model, effort, and summary badge for an Auto-mode or fixed-model run.
ResolvedAiTaskRoute ResolveTaskRoutingForPrompt(
    const AiEndpointConfig& cfg,
    std::string_view        prompt,
    bool                    is_design_review = false);

/// Non-secret JSON persistence helpers for AiEndpointConfig (never stores secrets).
std::string SerializeEndpointConfigJson(const AiEndpointConfig& cfg);
bool DeserializeEndpointConfigJson(std::string_view json_str, AiEndpointConfig& out_cfg);

/// Credential target isolation helpers for standalone smoke and automated desktop tests.
void SetCredentialTargetForTesting(std::string_view target_utf8);
void ResetCredentialTarget();

/// Stores, queries, enables/disables, lists, and deletes provider-level API keys in the OS
/// credential vault (Windows Credential Manager). One key per direct-API provider (DeepSeek,
/// Google Gemini, OpenAI/Codex compatible, Anthropic Claude) covers all models under that provider.
/// Never persists secrets to disk/JSON.
bool SaveApiKeyForProvider(AiProviderKind provider,
                           std::string_view api_key,
                           bool enabled = true);
ModelApiKeyStatus GetProviderApiKeyStatus(AiProviderKind provider);
bool SetProviderApiKeyEnabled(AiProviderKind provider, bool enabled);
bool LoadApiKeyForProvider(AiProviderKind provider,
                           std::string& out_key,
                           bool require_enabled = true);
bool HasStoredApiKeyForProvider(AiProviderKind provider);
bool DeleteApiKeyForProvider(AiProviderKind provider);
std::vector<ModelApiKeyInfo> ListStoredProviderApiKeys();

/// Compatibility aliases delegating to the provider-level shared key store above so
/// switching models within the same provider never requires re-entering an API key.
bool SaveApiKeyForModel(AiProviderKind provider,
                        std::string_view model,
                        std::string_view api_key,
                        bool enabled = true);
ModelApiKeyStatus GetModelApiKeyStatus(AiProviderKind provider, std::string_view model);
bool HasStoredApiKeyForModel(AiProviderKind provider, std::string_view model);
bool IsModelApiKeyEnabled(AiProviderKind provider, std::string_view model);
bool SetModelApiKeyEnabled(AiProviderKind provider, std::string_view model, bool enabled);
bool LoadApiKeyForModel(AiProviderKind provider,
                        std::string_view model,
                        std::string& out_key,
                        bool require_enabled = true);
bool DeleteApiKeyForModel(AiProviderKind provider, std::string_view model);
std::vector<ModelApiKeyInfo> ListStoredModelApiKeys();

/// Stores/loads/checks/deletes default API key in the OS credential vault (Windows Credential Manager).
bool SaveApiKey(std::string_view api_key);
bool LoadApiKey(std::string& out_key);
bool HasStoredApiKey();
bool DeleteApiKey();

/// Locates installed Antigravity Desktop executable (`Antigravity.exe`) via sanctioned Windows
/// install directories, registry entries, PATH, or user override.
std::string FindAntigravityDesktopExePath(std::string_view custom_override = {});

/// Launches Antigravity Desktop (opening workspace_dir when provided) or brings an existing
/// Antigravity Desktop window to the foreground.
bool LaunchOrFocusAntigravityDesktop(
    std::string_view desktop_exe_utf8,
    const std::filesystem::path& workspace_dir = {},
    std::string* out_error = nullptr);

/// Detects the active Windows system HTTP/HTTPS proxy URL (if configured), normalized for CLI env vars.
std::string DetectWindowsSystemHttpProxyUrl();

/// Locates installed official Antigravity CLI executable (`agy.exe` or `agy.cmd`) via custom override,
/// `LIXTEEN_AGY_CLI_EXE`, `%LOCALAPPDATA%\agy\bin\agy.exe`, PATH, or Antigravity install bin folders.
std::string FindAntigravityCliExePath(std::string_view custom_override = {});

struct AntigravityCliAuthStatus
{
    bool        cli_installed = false;
    bool        authenticated = false;
    std::string cli_path;
    std::string account_label;
    std::string tier_label;
    std::string raw_status;
    std::string error_message;
};

/// Probes `agy login --status` (supporting `.exe` and `.cmd`/`.bat`) without prompting interactively.
AntigravityCliAuthStatus CheckAntigravityCliAuthStatus(
    std::string_view custom_override = {},
    int timeout_ms = 12000);

/// Launches interactive `agy login` OAuth flow so `agy` shares the local Antigravity account subscription.
bool RunAntigravityCliInteractiveLogin(
    std::string_view cli_path_override = {},
    std::string* out_status = nullptr,
    std::string* out_error = nullptr,
    int timeout_ms = 120000);

/// Runs `agy logout` to clear stored Antigravity CLI credentials (used when switching accounts or signing out).
bool LogoutAntigravityCli(
    std::string_view cli_path_override = {},
    std::string* out_error = nullptr,
    int timeout_ms = 15000);

struct AntigravityCliInstallProgress
{
    std::string   phase;              ///< "manifest" | "downloading" | "verifying" | "installing" | "done"
    std::string   version;
    std::uint64_t downloaded_bytes = 0;
    std::uint64_t total_bytes      = 0;
    double        speed_bytes_sec  = 0.0;
    int           active_streams   = 0;
    bool          resumed_from_cache = false;
    std::string   status_text;
};

using AntigravityCliInstallProgressCallback = std::function<void(const AntigravityCliInstallProgress& prog)>;

struct AntigravityCliInstallOptions
{
    std::string           manifest_url_override;
    std::filesystem::path target_dir_override;
    std::filesystem::path staging_dir_override;
    int                   parallel_streams      = 8;
    std::uint64_t         chunk_size_bytes      = 2ULL * 1024ULL * 1024ULL;
    int                   stall_timeout_ms      = 45000;
    bool                  force_reinstall       = false;
    bool                  skip_post_install_cmd = false;
};

/// Queries whether an interrupted resumable Antigravity CLI download exists in staging.
bool QueryAntigravityCliCachedDownload(
    std::uint64_t* out_cached_bytes = nullptr,
    std::uint64_t* out_total_bytes = nullptr,
    std::string* out_version = nullptr,
    const std::filesystem::path& staging_dir_override = {});

/// Multi-stream resumable WinHTTP installer for official Antigravity CLI (`agy.exe`) with
/// SHA-512 verification, live progress reporting, and cooperative pause/cancel support.
bool InstallAntigravityCliWithProgress(
    const AntigravityCliInstallOptions& opts,
    std::string* out_cli_path = nullptr,
    std::string* out_log = nullptr,
    std::string* out_error = nullptr,
    const std::atomic<bool>* cancel_flag = nullptr,
    const AntigravityCliInstallProgressCallback& progress_cb = {});

/// Installs official Antigravity CLI to `%LOCALAPPDATA%\agy\bin\agy.exe` using TLS 1.2+ and Windows proxy.
bool InstallAntigravityCliOfficial(
    std::string* out_cli_path = nullptr,
    std::string* out_log = nullptr,
    std::string* out_error = nullptr,
    int timeout_ms = 0);

struct AntigravityCliStreamEvent
{
    std::string session_id;
    std::string text_delta;
    std::string tool_name;
    std::string tool_detail;
    bool        is_result = false;
    std::string final_result_text;
    bool        is_error = false;
    std::string error_message;
};

using AntigravityCliStreamCallback = std::function<void(const AntigravityCliStreamEvent& evt)>;

struct AntigravityCliRunRequest
{
    std::string           cli_path_override;
    std::string           prompt;
    std::string           model_tier;
    std::string           reasoning_effort;
    std::string           resume_session_id;
    std::filesystem::path working_dir;
    std::filesystem::path mcp_session_file_path;
    int                   timeout_seconds = 240;
    /// Opt-in only: pass approval/sandbox bypass flags to the external CLI.
    bool                  allow_unrestricted_autonomy = false;
};

struct AntigravityCliRunResult
{
    bool        ok            = false;
    bool        cancelled     = false;
    bool        resume_failed = false;
    int         exit_code     = -1;
    std::string cli_path;
    std::string session_id;
    std::string assistant_reply;
    std::string raw_stderr;
    std::string error_message;
};

/// Parses a single NDJSON line emitted by `agy -p ... --output-format stream-json`.
bool ParseAntigravityStreamJsonLine(std::string_view line_utf8, AntigravityCliStreamEvent& out_evt);

/// Executes headless `agy` prompt with streaming NDJSON parsing, proxy propagation,
/// session resume (auto-retrying once without `--resume` if stale), and cooperative cancel.
AntigravityCliRunResult RunAntigravityCliPrompt(
    const AntigravityCliRunRequest& req,
    const std::atomic<bool>* cancel_flag = nullptr,
    const AntigravityCliStreamCallback& stream_cb = {});

using CodexCliAuthStatus              = AntigravityCliAuthStatus;
using CodexCliInstallProgress         = AntigravityCliInstallProgress;
using CodexCliInstallProgressCallback = AntigravityCliInstallProgressCallback;
using CodexCliInstallOptions          = AntigravityCliInstallOptions;

/// Locates installed OpenAI Codex CLI (`codex.exe` or `codex.cmd`) via custom override,
/// `LIXTEEN_CODEX_CLI_EXE`, `%LOCALAPPDATA%\OpenAI\Codex\current\bin\codex.exe`,
/// `%LOCALAPPDATA%\Programs\OpenAI\Codex\bin\codex.exe`, `%APPDATA%\npm\codex.cmd`, or PATH.
std::string FindCodexCliExePath(std::string_view custom_override = {});

/// Probes `codex login status` without prompting interactively.
CodexCliAuthStatus CheckCodexCliAuthStatus(
    std::string_view custom_override = {},
    int timeout_ms = 12000);

/// Launches interactive `codex login` OAuth flow so `codex` shares the user's ChatGPT Plus/Pro/Team plan.
bool RunCodexCliInteractiveLogin(
    std::string_view cli_path_override = {},
    std::string* out_status = nullptr,
    std::string* out_error = nullptr,
    int timeout_ms = 180000);

/// Runs `codex logout` to clear stored OpenAI Codex CLI credentials (used when switching accounts or signing out).
bool LogoutCodexCli(
    std::string_view cli_path_override = {},
    std::string* out_error = nullptr,
    int timeout_ms = 15000);

/// Queries whether an interrupted resumable Codex CLI download exists in staging.
bool QueryCodexCliCachedDownload(
    std::uint64_t* out_cached_bytes = nullptr,
    std::uint64_t* out_total_bytes = nullptr,
    std::string* out_version = nullptr,
    const std::filesystem::path& staging_dir_override = {});

/// Multi-stream resumable WinHTTP installer for official OpenAI Codex CLI (`codex.exe`) with
/// SHA-256 verification, native `.tar.gz`/`.zip` extraction, PATH registration, and pause/resume.
bool InstallCodexCliWithProgress(
    const CodexCliInstallOptions& opts,
    std::string* out_cli_path = nullptr,
    std::string* out_log = nullptr,
    std::string* out_error = nullptr,
    const std::atomic<bool>* cancel_flag = nullptr,
    const CodexCliInstallProgressCallback& progress_cb = {});

/// Parses a single JSONL event emitted by `codex exec --json`.
bool ParseCodexExecJsonLine(std::string_view line_utf8, AntigravityCliStreamEvent& out_evt);

/// Executes headless `codex exec` / `codex exec resume` with JSONL streaming, proxy propagation,
/// model_reasoning_effort override, stale-resume fallback, and cooperative cancel.
AntigravityCliRunResult RunCodexCliPrompt(
    const AntigravityCliRunRequest& req,
    const std::atomic<bool>* cancel_flag = nullptr,
    const AntigravityCliStreamCallback& stream_cb = {});

/// Builds dialect-specific POST endpoint URL from base_url.
std::string ResolveEndpointUrl(const AiEndpointConfig& cfg);

struct DiscoveredModelInfo
{
    std::string              id;
    std::string              display_name;
    std::vector<std::string> supported_efforts;
    std::string              default_effort;
    int                      priority = 1000;
};

struct ProviderModelDiscoveryResult
{
    bool                             ok = false;
    int                              http_status = 0;
    std::vector<DiscoveredModelInfo> models;
    std::string                      error_message;
};

/// Queries live available models from provider HTTP API (`/models` or Gemini `v1beta/models`)
/// using api_key without persisting any secrets to disk.
ProviderModelDiscoveryResult FetchProviderModels(
    const AiEndpointConfig&  cfg,
    std::string_view         api_key,
    const AiHttpTransport&   transport = {},
    const std::atomic<bool>* cancel_flag = nullptr,
    int                      timeout_seconds = 15);

/// Non-secret local cache of discovered model IDs per provider & base_url.
std::vector<DiscoveredModelInfo> LoadCachedProviderModels(
    AiProviderKind   provider,
    std::string_view base_url = {});
void SaveCachedProviderModels(
    AiProviderKind                           provider,
    std::string_view                         base_url,
    const std::vector<DiscoveredModelInfo>&  models);

/// Reads locally available model candidates for Antigravity / Codex CLI (including ~/.codex cache).
std::vector<DiscoveredModelInfo> DiscoverLocalCliModels(AiProviderKind provider);

enum class AiReviewScope
{
    AutoStage = 0,
    SchematicOnly,
    PcbOnly,
    FullProject,
};

/// Infers review scope from natural-language user instructions and current project completion stage.
AiReviewScope DetectPromptReviewScope(
    std::string_view user_prompt,
    bool             has_schematic,
    bool             pcb_empty,
    bool             pcb_unrouted);

/// Resolves AutoStage into SchematicOnly or FullProject based on design snapshot completion.
AiReviewScope ResolveEffectiveReviewScope(
    AiReviewScope                 requested_scope,
    const DesignEvidenceSnapshot& snap);

std::string_view ReviewScopeBannerTextZh(AiReviewScope effective_scope) noexcept;
std::string_view ReviewScopeShortLabelZh(AiReviewScope scope) noexcept;

/// Builds system instructions incorporating the 22 canonical review rules and schema.
std::string BuildSystemPromptText(
    const AiEndpointConfig& cfg,
    AiReviewScope           review_scope = AiReviewScope::FullProject);

/// Unwraps markdown fences / <think> blocks and returns the JSON object payload.
std::string ExtractJsonObjectFromModelText(std::string_view text);

/// Maps a CanvasJumpTarget onto exact in-memory KiCad UUID/sheet/layer/IU coordinates.
lixteen::workbench::FocusTarget ResolveFindingFocusTarget(
    const DesignEvidenceSnapshot& snap,
    CanvasJumpTarget& jump_target);

struct AiReferenceReadResult
{
    bool        ok = false;
    std::string source;
    std::string source_type;  // "pdf" / "text" / "html" / "directory" / "url"
    std::string title;
    std::string content;
    bool        truncated = false;
    std::string error_message;
};

struct WebDatasheetHit
{
    std::string title;
    std::string url;
    std::string snippet;
    std::string source_engine;
};

struct WebDatasheetSearchResult
{
    bool                         ok = false;
    std::string                  query;
    std::vector<WebDatasheetHit> hits;
    std::string                  error_message;
};

/// Reads local reference file (.pdf/.md/.txt/.csv/.kicad_sch/.html), recursive folder listing,
/// or SSRF-safe public HTTP(S) datasheet/manual URL up to max_chars.
AiReferenceReadResult ReadAiReferenceMaterial(
    std::string_view source_or_url,
    int max_chars = 16000,
    int page_offset = 0,
    const AiHttpTransport& transport = {},
    const std::atomic<bool>* cancel_flag = nullptr);

/// Keyword-targeted overload: searches matching snippets across local files, PDFs, or recursive directories.
AiReferenceReadResult ReadAiReferenceMaterial(
    std::string_view source_or_url,
    int max_chars,
    int page_offset,
    const AiHttpTransport& transport,
    const std::atomic<bool>* cancel_flag,
    std::string_view keyword,
    bool recursive = true);

/// Searches online datasheets/application notes using public RSS/HTML search endpoints.
WebDatasheetSearchResult SearchOnlineDatasheets(
    std::string_view query,
    int max_results = 6,
    const AiHttpTransport& transport = {},
    const std::atomic<bool>* cancel_flag = nullptr);

/// Fetches readable plain text from a public HTTP(S) web page or raw PDF URL.
AiReferenceReadResult FetchPublicWebpageText(
    std::string_view url,
    int max_chars = 14000,
    const AiHttpTransport& transport = {},
    const std::atomic<bool>* cancel_flag = nullptr);

/// Executes read_reference_material / web_search_datasheet / fetch_webpage_text.
/// Returns empty string if tool_name is not one of these three reference/web tools.
/// Local file reads requested by the model are confined to cfg.reference_sources (plus
/// session grants) unless cfg.ai_file_read_trust_all is set; other paths go through the
/// registered LocalReferenceReadApprover and are denied when none is registered.
std::string ExecuteReferenceOrWebToolJson(
    const AiEndpointConfig& cfg,
    std::string_view tool_name,
    std::string_view args_json,
    const AiHttpTransport& transport = {},
    const std::atomic<bool>* cancel_flag = nullptr);

/// Describes one AI-initiated local file/folder read that needs user approval.
struct LocalReferenceReadRequest
{
    std::string path_utf8;              ///< Canonical absolute path requested by the model
    bool        is_directory    = false;
    bool        is_network_path = false; ///< UNC / \\?\UNC path (may leak NTLM credentials)
};

struct LocalReferenceReadDecision
{
    bool approved                       = false;
    bool remember_directory_for_session = false; ///< Grant the containing folder until restart
};

/// Approval callback; may be invoked from worker threads and must block until decided.
using LocalReferenceReadApprover = std::function<LocalReferenceReadDecision(const LocalReferenceReadRequest&)>;

/// Registers (or clears with an empty function) the process-wide approval callback.
void SetLocalReferenceReadApprover(LocalReferenceReadApprover approver);

/// Revokes all folders granted via remember_directory_for_session.
void ClearLocalReferenceReadSessionGrants();

/// SSRF check for model-chosen URLs: http(s) only, no embedded credentials, and the host must
/// not be loopback / private / link-local (including decimal, hex, octal and IPv6-mapped forms).
bool IsPublicHttpUrlForAiFetch(std::string_view url, std::string* err_out = nullptr);

/// Extended AI URL check: permits public URLs OR HTTP(S) endpoints explicitly added to
/// lixteen::workspace trusted sources with allow_ai_read=true.
bool IsAllowedHttpUrlForAiFetch(
    std::string_view url,
    bool*            out_is_trusted_internal = nullptr,
    std::string*     err_out                 = nullptr);

/// True when ip (or host literal) is loopback / private / link-local / reserved.
bool IsNonPublicIpAddressLiteral(std::string_view ip);

/// Checks whether a model-requested local path may be read without asking (pure policy check,
/// exposed for tests). Returns true when trust_all is set or the path lies inside an allowed root.
bool IsLocalReferencePathPreApproved(const AiEndpointConfig& cfg, std::string_view path_utf8);

/// Built-in WinHTTP transport fallback used outside libcurl-linked hosts.
AiHttpResponse DefaultWinHttpTransport(
    const AiHttpRequest& req,
    const std::atomic<bool>* cancel_flag = nullptr);

struct AiFindingValidationStats
{
    int verified_count             = 0;
    int downgraded_unverified_refs = 0;
    int downgraded_unverified_nets = 0;
    int dropped_hallucinated       = 0;
};

/// Validates AI-returned findings against known design component references and net names
/// when design evidence is provided (downgrading or filtering hallucinated refs/nets that do not
/// exist in the design), and prefixes AI finding titles with `[AI 建议 · 置信度:...]` so they are
/// visually distinct from deterministic native ERC/DRC errors.
AiFindingValidationStats ValidateAndTagAiReviewFindings(
    const DesignEvidenceSnapshot& snap,
    std::vector<AiCheckFinding>&  findings,
    bool                          drop_hallucinated_refs = false);

/// Executes multi-turn read-only tool-calling AI design review against snap.
AiReviewSessionResult RunAiDesignReviewSession(
    const AiEndpointConfig& cfg,
    const DesignEvidenceSnapshot& snap,
    std::string_view api_key_override = {},
    const AiHttpTransport& transport = {},
    const std::atomic<bool>* cancel_flag = nullptr,
    const AiProgressCallback& progress_cb = {},
    AiReviewScope review_scope = AiReviewScope::AutoStage);

/// Exports unified ERC/DRC/Import diagnostics and optional 22-rule AI review result
/// to UTF-8 Markdown without ever reading or writing any secret credentials.
std::string FormatDiagnosticsAndAiReportMarkdown(
    std::string_view project_name,
    const lixteen::workbench::MessagesBoard& board,
    const AiReviewSessionResult* last_ai_result = nullptr);

/// Exports unified ERC/DRC/Import diagnostics and optional 22-rule AI review result
/// to UTF-8 structured JSON without ever reading or writing any secret credentials.
std::string FormatDiagnosticsAndAiReportJson(
    std::string_view project_name,
    const lixteen::workbench::MessagesBoard& board,
    const AiReviewSessionResult* last_ai_result = nullptr);

}  // namespace lixteen::ai
