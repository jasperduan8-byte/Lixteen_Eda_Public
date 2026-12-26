#include "lixteen/cloud/cloud_sync.h"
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
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace lixteen::cloud
{
namespace
{

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

constexpr const char* kSyncSettingsFilename = "lixteen_cloud_sync_settings.json";
constexpr const char* kE2eeAadString        = "lixteen-e2ee-eda:v1";

bool ContainsSensitiveKeyToken(std::string_view key)
{
    const std::string low = ToLowerAscii(key);
    static constexpr std::array<std::string_view, 13> kBlockedSubstrings = {
        "api_key",   "apikey",     "sessiontoken", "session_token", "authbearer",
        "auth_bearer", "secret",   "password",     "passphrase",    "credential",
        "cookie",    "private_key", "access_token",
    };
    for (std::string_view bad : kBlockedSubstrings)
    {
        if (low.find(bad) != std::string::npos) return true;
    }
    if (low == "token" || low == "bearer" || low == "key" || low == "authorization")
    {
        return true;
    }
    return false;
}

void StripSensitiveKeysRecursive(nlohmann::json& node, bool strip_local_paths)
{
    if (node.is_object())
    {
        std::vector<std::string> toErase;
        for (auto it = node.begin(); it != node.end(); ++it)
        {
            const std::string low = ToLowerAscii(it.key());
            bool              drop = ContainsSensitiveKeyToken(low);
            if (!drop && strip_local_paths)
            {
                if (low.find("custom_dir") != std::string::npos ||
                    low.find("local_path") != std::string::npos ||
                    low.find("exe_path") != std::string::npos ||
                    low.find("desktop_path") != std::string::npos ||
                    low == "skipped_update_version" ||
                    low == "reference_dirs" ||
                    low == "reference_folders")
                {
                    drop = true;
                }
            }
            if (drop)
            {
                toErase.push_back(it.key());
            }
            else
            {
                StripSensitiveKeysRecursive(it.value(), strip_local_paths);
            }
        }
        for (const auto& k : toErase)
        {
            node.erase(k);
        }
    }
    else if (node.is_array())
    {
        for (auto& el : node)
        {
            StripSensitiveKeysRecursive(el, strip_local_paths);
        }
    }
}

std::string ReadSmallTextFile(const std::filesystem::path& path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool WriteSmallTextFile(const std::filesystem::path& path, const std::string& content)
{
    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return ofs.good();
}

}  // namespace

std::string SanitizeUiPrefsJsonForSync(std::string_view raw_json)
{
    if (raw_json.empty()) return {};
    nlohmann::json obj = nlohmann::json::parse(raw_json.begin(), raw_json.end(), nullptr, false);
    if (!obj.is_object()) return {};
    StripSensitiveKeysRecursive(obj, true);
    // Explicitly never sync machine-specific auto-save directory or skipped installer update tag
    obj.erase("auto_save_custom_dir");
    obj.erase("skipped_update_version");
    return obj.dump();
}

std::string SanitizeAiPrefsJsonForSync(std::string_view raw_json)
{
    if (raw_json.empty()) return {};
    const nlohmann::json parsed =
        nlohmann::json::parse(raw_json.begin(), raw_json.end(), nullptr, false);
    if (!parsed.is_object()) return {};

    // Strict allow-list of non-secret AI routing/model/effort preferences
    static const std::unordered_set<std::string> kSafeKeys = {
        "version",          "provider",          "model",              "custom_model",
        "endpoint_url",     "api_base_url",      "reasoning_effort",   "thinking_effort",
        "timeout_sec",      "timeout_ms",        "max_tokens",         "temperature",
        "copilot_mode",     "review_scope",      "access_mode",        "codex_model",
        "antigravity_model","use_cli_bridge",    "enable_web_search",  "auto_approve_level",
        "provider_kind",    "model_id",          "display_name",       "language",
    };

    nlohmann::json out = nlohmann::json::object();
    for (auto it = parsed.begin(); it != parsed.end(); ++it)
    {
        const std::string low = ToLowerAscii(it.key());
        if (ContainsSensitiveKeyToken(low)) continue;
        if (kSafeKeys.find(low) != kSafeKeys.end())
        {
            nlohmann::json val = it.value();
            StripSensitiveKeysRecursive(val, true);
            out[it.key()] = std::move(val);
        }
    }
    return out.empty() ? std::string() : out.dump();
}

std::string SanitizeEditorPrefsJsonForSync(std::string_view raw_json)
{
    if (raw_json.empty()) return {};
    nlohmann::json obj = nlohmann::json::parse(raw_json.begin(), raw_json.end(), nullptr, false);
    if (!obj.is_object()) return {};
    StripSensitiveKeysRecursive(obj, true);
    return obj.dump();
}

bool IsSafeCustomPromptFilename(std::string_view filename)
{
    if (filename.size() < 4 || filename.size() > 120) return false;
    if (filename.find("..") != std::string_view::npos) return false;
    for (unsigned char c : filename)
    {
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|')
        {
            return false;
        }
    }
    const std::string low = ToLowerAscii(filename);
    return low.size() >= 4 && low.compare(low.size() - 3, 3, ".md") == 0;
}

EdaSyncPayload SanitizeEdaSyncPayload(const EdaSyncPayload& payload)
{
    EdaSyncPayload clean;
    clean.schema_version  = 1;
    clean.app             = "lixteen-eda";
    clean.exported_at_iso = payload.exported_at_iso.empty() ? FormatCurrentUtcIso8601() : payload.exported_at_iso;
    clean.device_label    = TrimAscii(payload.device_label).empty()
                                ? DefaultCloudDeviceLabel()
                                : TrimAscii(payload.device_label).substr(0, 64);
    clean.scopes          = payload.scopes;

    if (clean.scopes.ui_prefs)
    {
        clean.ui_prefs_json = SanitizeUiPrefsJsonForSync(payload.ui_prefs_json);
    }
    if (clean.scopes.hotkeys && !payload.hotkeys_json.empty())
    {
        nlohmann::json hk = nlohmann::json::parse(payload.hotkeys_json, nullptr, false);
        if (hk.is_object())
        {
            StripSensitiveKeysRecursive(hk, false);
            clean.hotkeys_json = hk.dump();
        }
    }
    if (clean.scopes.editor_prefs)
    {
        clean.sch_prefs_json = SanitizeEditorPrefsJsonForSync(payload.sch_prefs_json);
        clean.pcb_prefs_json = SanitizeEditorPrefsJsonForSync(payload.pcb_prefs_json);
    }
    if (clean.scopes.ai_prompts)
    {
        clean.ai_prefs_json = SanitizeAiPrefsJsonForSync(payload.ai_prefs_json);
        constexpr size_t kMaxPromptFiles = 40;
        constexpr size_t kMaxSinglePromptBytes = 128 * 1024;
        for (const auto& pf : payload.custom_prompts)
        {
            if (clean.custom_prompts.size() >= kMaxPromptFiles) break;
            if ((pf.domain != "review" && pf.domain != "mcp") ||
                !IsSafeCustomPromptFilename(pf.filename) ||
                pf.content.size() > kMaxSinglePromptBytes)
            {
                continue;
            }
            clean.custom_prompts.push_back(pf);
        }
    }
    return clean;
}

std::string SerializeEdaSyncPayloadJson(const EdaSyncPayload& payload)
{
    const EdaSyncPayload clean = SanitizeEdaSyncPayload(payload);
    nlohmann::json       j     = {
        {"schemaVersion", clean.schema_version},
        {"app", clean.app},
        {"exportedAtIso", clean.exported_at_iso},
        {"deviceLabel", clean.device_label},
        {"scopes",
         {
             {"uiPrefs", clean.scopes.ui_prefs},
             {"hotkeys", clean.scopes.hotkeys},
             {"editorPrefs", clean.scopes.editor_prefs},
             {"aiPrompts", clean.scopes.ai_prompts},
         }},
    };

    if (!clean.ui_prefs_json.empty())
    {
        auto u = nlohmann::json::parse(clean.ui_prefs_json, nullptr, false);
        if (u.is_object()) j["uiPrefs"] = std::move(u);
    }
    if (!clean.hotkeys_json.empty())
    {
        auto h = nlohmann::json::parse(clean.hotkeys_json, nullptr, false);
        if (h.is_object()) j["hotkeys"] = std::move(h);
    }
    if (!clean.sch_prefs_json.empty())
    {
        auto s = nlohmann::json::parse(clean.sch_prefs_json, nullptr, false);
        if (s.is_object()) j["schPrefs"] = std::move(s);
    }
    if (!clean.pcb_prefs_json.empty())
    {
        auto p = nlohmann::json::parse(clean.pcb_prefs_json, nullptr, false);
        if (p.is_object()) j["pcbPrefs"] = std::move(p);
    }
    if (!clean.ai_prefs_json.empty())
    {
        auto a = nlohmann::json::parse(clean.ai_prefs_json, nullptr, false);
        if (a.is_object()) j["aiPrefs"] = std::move(a);
    }
    if (!clean.custom_prompts.empty())
    {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& pf : clean.custom_prompts)
        {
            arr.push_back({
                {"domain", pf.domain},
                {"filename", pf.filename},
                {"content", pf.content},
            });
        }
        j["customPrompts"] = std::move(arr);
    }
    return j.dump();
}

std::string ComputeEdaSyncPayloadContentHash(const EdaSyncPayload& payload)
{
    EdaSyncPayload normalized = SanitizeEdaSyncPayload(payload);
    normalized.exported_at_iso.clear();
    return ComputeSha256Hex(SerializeEdaSyncPayloadJson(normalized));
}

bool ParseEdaSyncPayloadJson(std::string_view raw_json,
                             EdaSyncPayload&  out_payload,
                             std::string*     err_out)
{
    out_payload = EdaSyncPayload{};
    const nlohmann::json j = nlohmann::json::parse(raw_json.begin(), raw_json.end(), nullptr, false);
    if (!j.is_object())
    {
        if (err_out) *err_out = "同步载荷 JSON 格式无效。";
        return false;
    }
    if (j.value("schemaVersion", 0) != 1 || j.value("app", std::string()) != "lixteen-eda")
    {
        if (err_out) *err_out = "同步载荷不是有效的 ViaLeap v1 配置包。";
        return false;
    }

    EdaSyncPayload raw;
    raw.schema_version  = 1;
    raw.app             = "lixteen-eda";
    raw.exported_at_iso = j.value("exportedAtIso", std::string());
    raw.device_label    = j.value("deviceLabel", std::string());
    if (j.contains("scopes") && j["scopes"].is_object())
    {
        const auto& sc        = j["scopes"];
        raw.scopes.ui_prefs     = sc.value("uiPrefs", true);
        raw.scopes.hotkeys      = sc.value("hotkeys", true);
        raw.scopes.editor_prefs = sc.value("editorPrefs", true);
        raw.scopes.ai_prompts   = sc.value("aiPrompts", true);
    }
    if (j.contains("uiPrefs") && j["uiPrefs"].is_object())
    {
        raw.ui_prefs_json = j["uiPrefs"].dump();
    }
    if (j.contains("hotkeys") && j["hotkeys"].is_object())
    {
        raw.hotkeys_json = j["hotkeys"].dump();
    }
    if (j.contains("schPrefs") && j["schPrefs"].is_object())
    {
        raw.sch_prefs_json = j["schPrefs"].dump();
    }
    if (j.contains("pcbPrefs") && j["pcbPrefs"].is_object())
    {
        raw.pcb_prefs_json = j["pcbPrefs"].dump();
    }
    if (j.contains("aiPrefs") && j["aiPrefs"].is_object())
    {
        raw.ai_prefs_json = j["aiPrefs"].dump();
    }
    if (j.contains("customPrompts") && j["customPrompts"].is_array())
    {
        for (const auto& item : j["customPrompts"])
        {
            if (!item.is_object()) continue;
            EdaCustomPromptFile pf;
            pf.domain   = item.value("domain", std::string());
            pf.filename = item.value("filename", std::string());
            pf.content  = item.value("content", std::string());
            raw.custom_prompts.push_back(std::move(pf));
        }
    }

    out_payload = SanitizeEdaSyncPayload(raw);
    return true;
}

std::string ComputeEnvelopeFingerprint(const EdaSyncEnvelope& envelope)
{
    const std::string seed = envelope.format + "|" + std::to_string(envelope.version) + "|" +
                             envelope.payload_sha256_hex + "|" + envelope.exported_at_iso;
    const std::string hex = ComputeSha256Hex(seed);
    if (hex.size() < 8) return "0000-0000";
    std::string up = hex.substr(0, 8);
    for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return up.substr(0, 4) + "-" + up.substr(4, 4);
}

bool BuildPlainEdaSyncEnvelope(const EdaSyncPayload& payload,
                               EdaSyncEnvelope&      out_envelope,
                               int64_t               revision,
                               std::string*          err_out)
{
    out_envelope = EdaSyncEnvelope{};
    const EdaSyncPayload clean     = SanitizeEdaSyncPayload(payload);
    const std::string    plainJson = SerializeEdaSyncPayloadJson(clean);
    if (plainJson.size() > kEdaSyncMaxEnvelopeBytes)
    {
        if (err_out) *err_out = "同步配置包体积超出 2 MB 上限。";
        return false;
    }

    out_envelope.format             = kEdaSyncPlainFormat;
    out_envelope.version            = kEdaSyncEnvelopeVersion;
    out_envelope.encrypted          = false;
    out_envelope.payload_json       = plainJson;
    out_envelope.payload_sha256_hex = ComputeSha256Hex(plainJson);
    out_envelope.device_label       = clean.device_label;
    out_envelope.exported_at_iso    = clean.exported_at_iso;
    out_envelope.revision           = revision;
    return true;
}

bool EncryptEdaSyncEnvelope(const EdaSyncPayload& payload,
                            std::string_view      passphrase,
                            EdaSyncEnvelope&      out_envelope,
                            int64_t               revision,
                            int                   iterations,
                            std::string*          err_out)
{
    out_envelope = EdaSyncEnvelope{};
    if (TrimAscii(passphrase).size() < kEdaSyncMinPassphraseLength)
    {
        if (err_out) *err_out = "端到端同步口令长度至少需要 8 位字符。";
        return false;
    }

    const int            iters     = std::max(kEdaSyncMinPbkdf2Iterations, iterations);
    const EdaSyncPayload clean     = SanitizeEdaSyncPayload(payload);
    const std::string    plainJson = SerializeEdaSyncPayloadJson(clean);
    const std::string    shaHex    = ComputeSha256Hex(plainJson);

    std::vector<std::uint8_t> salt(16, 0);
    std::vector<std::uint8_t> iv(12, 0);
    if (!CryptoRandomBytes(salt.data(), salt.size()) || !CryptoRandomBytes(iv.data(), iv.size()))
    {
        if (err_out) *err_out = "无法生成加密安全随机数。";
        return false;
    }

    std::vector<std::uint8_t> key32;
    if (!CryptoPbkdf2Sha256(passphrase, salt, iters, key32))
    {
        if (err_out) *err_out = "PBKDF2 密钥派生失败。";
        return false;
    }

    std::vector<std::uint8_t> cipherPlusTag;
    const bool encOk = CryptoAes256GcmEncrypt(key32, iv, kE2eeAadString, plainJson, cipherPlusTag);
    std::fill(key32.begin(), key32.end(), 0);
    if (!encOk)
    {
        if (err_out) *err_out = "AES-256-GCM 加密同步载荷失败。";
        return false;
    }

    out_envelope.format             = kEdaSyncE2eeFormat;
    out_envelope.version            = kEdaSyncEnvelopeVersion;
    out_envelope.encrypted          = true;
    out_envelope.kdf                = "PBKDF2-HMAC-SHA256";
    out_envelope.iterations         = iters;
    out_envelope.cipher             = "AES-256-GCM";
    out_envelope.salt_base64        = Base64Encode(salt);
    out_envelope.iv_base64          = Base64Encode(iv);
    out_envelope.ciphertext_base64  = Base64Encode(cipherPlusTag);
    out_envelope.payload_sha256_hex = shaHex;
    out_envelope.device_label       = clean.device_label;
    out_envelope.exported_at_iso    = clean.exported_at_iso;
    out_envelope.revision           = revision;
    return true;
}

std::string SerializeEdaSyncEnvelopeJson(const EdaSyncEnvelope& envelope)
{
    nlohmann::json j = {
        {"format", envelope.format},
        {"version", envelope.version},
        {"encrypted", envelope.encrypted},
        {"payloadSha256Hex", envelope.payload_sha256_hex},
        {"deviceLabel", envelope.device_label},
        {"exportedAtIso", envelope.exported_at_iso},
        {"revision", envelope.revision},
    };
    if (envelope.encrypted)
    {
        j["kdf"]              = envelope.kdf;
        j["iterations"]       = envelope.iterations;
        j["cipher"]           = envelope.cipher;
        j["saltBase64"]       = envelope.salt_base64;
        j["ivBase64"]         = envelope.iv_base64;
        j["ciphertextBase64"] = envelope.ciphertext_base64;
    }
    else
    {
        nlohmann::json p = nlohmann::json::parse(envelope.payload_json, nullptr, false);
        if (p.is_object())
        {
            j["payload"] = std::move(p);
        }
    }
    return j.dump(2);
}

bool ParseEdaSyncEnvelopeJson(std::string_view raw_json,
                              EdaSyncEnvelope& out_envelope,
                              std::string*     err_out)
{
    out_envelope = EdaSyncEnvelope{};
    nlohmann::json j = nlohmann::json::parse(raw_json.begin(), raw_json.end(), nullptr, false);
    if (!j.is_object())
    {
        if (err_out) *err_out = "同步包 JSON 格式无效。";
        return false;
    }

    // Support both bare envelope JSON and server-wrapped { ok, revision, envelope }
    int64_t wrapperRev = 0;
    if (j.contains("envelope") && j["envelope"].is_object())
    {
        wrapperRev = j.value("revision", static_cast<int64_t>(0));
        j          = j["envelope"];
    }
    else if (j.contains("data") && j["data"].is_object() && j["data"].contains("envelope") &&
             j["data"]["envelope"].is_object())
    {
        wrapperRev = j["data"].value("revision", static_cast<int64_t>(0));
        j          = j["data"]["envelope"];
    }

    out_envelope.format             = j.value("format", std::string());
    out_envelope.version            = j.value("version", 0);
    out_envelope.encrypted          = j.value("encrypted", out_envelope.format == kEdaSyncE2eeFormat);
    out_envelope.payload_sha256_hex = ToLowerAscii(TrimAscii(j.value("payloadSha256Hex", std::string())));
    out_envelope.device_label       = j.value("deviceLabel", std::string());
    out_envelope.exported_at_iso    = j.value("exportedAtIso", std::string());
    out_envelope.revision           = j.value("revision", wrapperRev);
    if (out_envelope.revision == 0 && wrapperRev > 0)
    {
        out_envelope.revision = wrapperRev;
    }

    if (out_envelope.version != kEdaSyncEnvelopeVersion)
    {
        if (err_out) *err_out = "不支持的同步包版本。";
        return false;
    }

    if (out_envelope.encrypted)
    {
        if (out_envelope.format != kEdaSyncE2eeFormat)
        {
            if (err_out) *err_out = "加密同步包格式头不匹配。";
            return false;
        }
        out_envelope.kdf               = j.value("kdf", std::string());
        out_envelope.iterations        = j.value("iterations", 0);
        out_envelope.cipher            = j.value("cipher", std::string());
        out_envelope.salt_base64       = j.value("saltBase64", std::string());
        out_envelope.iv_base64         = j.value("ivBase64", std::string());
        out_envelope.ciphertext_base64 = j.value("ciphertextBase64", std::string());
        if (out_envelope.kdf != "PBKDF2-HMAC-SHA256" || out_envelope.cipher != "AES-256-GCM" ||
            out_envelope.iterations < kEdaSyncMinPbkdf2Iterations ||
            out_envelope.salt_base64.empty() || out_envelope.iv_base64.empty() ||
            out_envelope.ciphertext_base64.empty() || out_envelope.payload_sha256_hex.empty())
        {
            if (err_out) *err_out = "加密同步包头校验失败或算法参数不受支持。";
            return false;
        }
    }
    else
    {
        if (out_envelope.format != kEdaSyncPlainFormat)
        {
            if (err_out) *err_out = "同步包格式标识不是 ViaLeap 同步包。";
            return false;
        }
        if (!j.contains("payload") || !j["payload"].is_object())
        {
            if (err_out) *err_out = "同步包缺少 payload 数据节。";
            return false;
        }
        out_envelope.payload_json = j["payload"].dump();
    }
    return true;
}

bool UnpackEdaSyncEnvelope(const EdaSyncEnvelope& envelope,
                           std::string_view       passphrase_if_encrypted,
                           EdaSyncPayload&        out_payload,
                           CloudSyncStatusKind*   out_status,
                           std::string*           err_out)
{
    out_payload = EdaSyncPayload{};
    auto setErr = [&](CloudSyncStatusKind st, const char* msg)
    {
        if (out_status) *out_status = st;
        if (err_out) *err_out = msg;
        return false;
    };

    if (!envelope.encrypted)
    {
        if (envelope.format != kEdaSyncPlainFormat || envelope.payload_json.empty())
        {
            return setErr(CloudSyncStatusKind::InvalidPayload, "同步包结构无效。");
        }
        if (!envelope.payload_sha256_hex.empty())
        {
            const std::string actual = ComputeSha256Hex(envelope.payload_json);
            // Re-canonicalize check in case server re-ordered JSON keys inside payload object
            if (actual != envelope.payload_sha256_hex)
            {
                EdaSyncPayload temp;
                if (!ParseEdaSyncPayloadJson(envelope.payload_json, temp, nullptr) ||
                    ComputeSha256Hex(SerializeEdaSyncPayloadJson(temp)) != envelope.payload_sha256_hex)
                {
                    // Only flag integrity error if both raw and canonical hashes differ
                    return setErr(CloudSyncStatusKind::IntegrityError, "同步包 SHA-256 完整性校验不一致。");
                }
            }
        }
        std::string parseErr;
        if (!ParseEdaSyncPayloadJson(envelope.payload_json, out_payload, &parseErr))
        {
            if (out_status) *out_status = CloudSyncStatusKind::InvalidPayload;
            if (err_out) *err_out = parseErr;
            return false;
        }
        if (out_status) *out_status = CloudSyncStatusKind::Ok;
        return true;
    }

    // Encrypted E2EE path
    if (TrimAscii(passphrase_if_encrypted).size() < kEdaSyncMinPassphraseLength)
    {
        return setErr(CloudSyncStatusKind::PassphraseRequired,
                      "云端同步包已启用端到端加密（E2EE），请输入至少 8 位同步口令解密。");
    }

    std::vector<std::uint8_t> salt, iv, cipherPlusTag;
    if (!Base64Decode(envelope.salt_base64, salt) || !Base64Decode(envelope.iv_base64, iv) ||
        !Base64Decode(envelope.ciphertext_base64, cipherPlusTag) ||
        salt.size() < 8 || iv.size() != 12 || cipherPlusTag.size() < 16)
    {
        return setErr(CloudSyncStatusKind::InvalidPayload, "加密同步包 Salt / IV / 密文长度无效。");
    }

    std::vector<std::uint8_t> key32;
    if (!CryptoPbkdf2Sha256(passphrase_if_encrypted, salt, envelope.iterations, key32))
    {
        return setErr(CloudSyncStatusKind::DecryptFailed, "密钥派生失败。");
    }

    std::string plainJson;
    const bool  decOk = CryptoAes256GcmDecrypt(key32, iv, kE2eeAadString, cipherPlusTag, plainJson);
    std::fill(key32.begin(), key32.end(), 0);
    if (!decOk)
    {
        return setErr(CloudSyncStatusKind::DecryptFailed, "解密失败：同步口令错误或密文已被篡改。");
    }

    const std::string actualSha = ComputeSha256Hex(plainJson);
    if (actualSha != envelope.payload_sha256_hex)
    {
        return setErr(CloudSyncStatusKind::IntegrityError, "解密后内容 SHA-256 完整性校验不一致。");
    }

    std::string parseErr;
    if (!ParseEdaSyncPayloadJson(plainJson, out_payload, &parseErr))
    {
        if (out_status) *out_status = CloudSyncStatusKind::InvalidPayload;
        if (err_out) *err_out = parseErr;
        return false;
    }
    if (out_status) *out_status = CloudSyncStatusKind::Ok;
    return true;
}

CloudSyncOpResult PushEdaSyncOnline(std::string_view        sync_url,
                                    std::string_view        bearer_token,
                                    const EdaSyncPayload&   payload,
                                    CloudSyncEncryptionMode encryption_mode,
                                    std::string_view        passphrase_if_e2ee,
                                    int64_t                 expected_revision,
                                    bool                    force_overwrite)
{
    CloudSyncOpResult res;
    if (TrimAscii(bearer_token).empty())
    {
        res.status  = CloudSyncStatusKind::NotLoggedIn;
        res.message = "请先登录 ViaLeap 账号后再进行云同步。";
        return res;
    }

    EdaSyncEnvelope env;
    std::string     packErr;
    const int64_t   nextRev = expected_revision >= 0 ? (expected_revision + 1) : 1;
    const bool      packOk  = (encryption_mode == CloudSyncEncryptionMode::E2eePassphrase)
                                  ? EncryptEdaSyncEnvelope(payload, passphrase_if_e2ee, env, nextRev,
                                                           kEdaSyncDefaultPbkdf2Iters, &packErr)
                                  : BuildPlainEdaSyncEnvelope(payload, env, nextRev, &packErr);
    if (!packOk)
    {
        res.status  = (encryption_mode == CloudSyncEncryptionMode::E2eePassphrase &&
                      TrimAscii(passphrase_if_e2ee).size() < kEdaSyncMinPassphraseLength)
                          ? CloudSyncStatusKind::PassphraseRequired
                          : CloudSyncStatusKind::InvalidPayload;
        res.message = packErr.empty() ? "构建同步数据包失败。" : packErr;
        return res;
    }

    res.envelope_json      = SerializeEdaSyncEnvelopeJson(env);
    res.fingerprint        = ComputeEnvelopeFingerprint(env);
    res.payload_sha256_hex = env.payload_sha256_hex;
    res.remote_encrypted   = env.encrypted;

    if (res.envelope_json.size() > kEdaSyncMaxEnvelopeBytes)
    {
        res.status  = CloudSyncStatusKind::InvalidPayload;
        res.message = "同步包体积超过 2 MB，请精简自定义提示词后再试。";
        return res;
    }

    CloudHttpRequest req;
    req.method       = "PUT";
    req.url          = std::string(sync_url);
    req.bearer_token = TrimAscii(bearer_token);
    req.body         = res.envelope_json;
    req.content_type = "application/json";
    if (expected_revision >= 0 && !force_overwrite)
    {
        req.extra_headers.emplace_back("X-Lixteen-Expected-Revision", std::to_string(expected_revision));
    }
    if (force_overwrite)
    {
        req.extra_headers.emplace_back("X-Lixteen-Force", "1");
    }

    const CloudHttpResponse http = ExecuteCloudHttpRequest(req);
    res.http_status              = http.http_status;
    if (!http.transport_ok)
    {
        res.status  = CloudSyncStatusKind::NetworkError;
        res.message = http.error_message.empty() ? "无法连接云同步服务器，请检查网络。" : http.error_message;
        return res;
    }

    const nlohmann::json respJson = nlohmann::json::parse(http.body, nullptr, false);
    if (http.http_status == 401)
    {
        res.status  = CloudSyncStatusKind::Unauthorized;
        res.message = "云账号登录态已过期，请重新登录。";
        return res;
    }
    if (http.http_status == 409)
    {
        res.status = CloudSyncStatusKind::Conflict;
        if (respJson.is_object())
        {
            res.remote_revision        = respJson.value("revision", static_cast<int64_t>(0));
            res.remote_device_label    = respJson.value("deviceLabel", std::string());
            res.remote_exported_at_iso = respJson.value("exportedAtIso", std::string());
            res.message                = respJson.value("message", std::string());
        }
        if (res.message.empty())
        {
            res.message = "检测到云端已有更新版本，请选择以云端覆盖本地或以本地覆盖云端。";
        }
        return res;
    }
    if (http.http_status < 200 || http.http_status >= 300)
    {
        res.status = CloudSyncStatusKind::ServerError;
        if (respJson.is_object() && respJson.contains("message") && respJson["message"].is_string())
        {
            res.message = respJson["message"].get<std::string>();
        }
        else if (http.http_status == 404)
        {
            res.message = "云服务器尚未部署 /api/eda-sync 接口（HTTP 404），请参考部署文档启用。";
        }
        else
        {
            res.message = "上传云端同步包失败（HTTP " + std::to_string(http.http_status) + "）。";
        }
        return res;
    }

    int64_t serverRev = nextRev;
    if (!http.server_revision.empty())
    {
        serverRev = std::atoll(http.server_revision.c_str());
    }
    if (respJson.is_object() && respJson.contains("revision") && respJson["revision"].is_number_integer())
    {
        serverRev = respJson["revision"].get<int64_t>();
    }
    else if (respJson.is_object() && respJson.contains("data") && respJson["data"].is_object() &&
             respJson["data"].contains("revision") && respJson["data"]["revision"].is_number_integer())
    {
        serverRev = respJson["data"]["revision"].get<int64_t>();
    }

    res.ok                     = true;
    res.status                 = CloudSyncStatusKind::Ok;
    res.remote_revision        = std::max<int64_t>(1, serverRev);
    res.remote_device_label    = env.device_label;
    res.remote_exported_at_iso = env.exported_at_iso;
    res.message                = env.encrypted
                                     ? ("已上传端到端加密配置包（指纹 " + res.fingerprint + " · rev #" +
                                        std::to_string(res.remote_revision) + "）")
                                     : ("已同步本机设置与快捷键至云端（指纹 " + res.fingerprint +
                                        " · rev #" + std::to_string(res.remote_revision) + "）");
    return res;
}

CloudSyncOpResult PullEdaSyncOnline(std::string_view sync_url,
                                    std::string_view bearer_token,
                                    std::string_view passphrase_if_encrypted)
{
    CloudSyncOpResult res;
    if (TrimAscii(bearer_token).empty())
    {
        res.status  = CloudSyncStatusKind::NotLoggedIn;
        res.message = "请先登录 ViaLeap 账号后再拉取云端配置。";
        return res;
    }

    CloudHttpRequest req;
    req.method       = "GET";
    req.url          = std::string(sync_url);
    req.bearer_token = TrimAscii(bearer_token);
    req.content_type.clear();

    const CloudHttpResponse http = ExecuteCloudHttpRequest(req);
    res.http_status              = http.http_status;
    if (!http.transport_ok)
    {
        res.status  = CloudSyncStatusKind::NetworkError;
        res.message = http.error_message.empty() ? "无法连接云同步服务器。" : http.error_message;
        return res;
    }
    if (http.http_status == 401)
    {
        res.status  = CloudSyncStatusKind::Unauthorized;
        res.message = "云账号登录态已过期，请重新登录。";
        return res;
    }
    if (http.http_status == 404 || http.http_status == 204)
    {
        res.status  = CloudSyncStatusKind::NotFound;
        res.message = "云端尚无 ViaLeap 同步记录，可先将当前设备设置上传至云端。";
        return res;
    }
    if (http.http_status < 200 || http.http_status >= 300)
    {
        res.status  = CloudSyncStatusKind::ServerError;
        res.message = "拉取云端同步包失败（HTTP " + std::to_string(http.http_status) + "）。";
        return res;
    }

    EdaSyncEnvelope env;
    std::string     parseErr;
    if (!ParseEdaSyncEnvelopeJson(http.body, env, &parseErr))
    {
        res.status  = CloudSyncStatusKind::InvalidPayload;
        res.message = parseErr.empty() ? "云端返回的数据包格式无效。" : parseErr;
        return res;
    }
    if (env.revision == 0 && !http.server_revision.empty())
    {
        env.revision = std::atoll(http.server_revision.c_str());
    }

    res.envelope_json          = http.body;
    res.remote_revision        = env.revision;
    res.remote_device_label    = env.device_label;
    res.remote_exported_at_iso = env.exported_at_iso;
    res.fingerprint            = ComputeEnvelopeFingerprint(env);
    res.payload_sha256_hex     = env.payload_sha256_hex;
    res.remote_encrypted       = env.encrypted;

    EdaSyncPayload      unpacked;
    CloudSyncStatusKind st = CloudSyncStatusKind::Ok;
    std::string         unpackErr;
    if (!UnpackEdaSyncEnvelope(env, passphrase_if_encrypted, unpacked, &st, &unpackErr))
    {
        res.status  = st;
        res.message = unpackErr.empty() ? "解析云端同步包失败。" : unpackErr;
        return res;
    }

    res.ok      = true;
    res.status  = CloudSyncStatusKind::Ok;
    res.payload = std::move(unpacked);
    res.message = env.encrypted
                      ? ("已从云端拉取并解密同步包（指纹 " + res.fingerprint + "）")
                      : ("已从云端拉取最新配置与快捷键（指纹 " + res.fingerprint + "）");
    return res;
}

std::string DefaultCloudDeviceLabel()
{
#ifdef _WIN32
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD   sz = static_cast<DWORD>(std::size(buf));
    if (::GetComputerNameW(buf, &sz) && sz > 0)
    {
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(sz), nullptr, 0, nullptr, nullptr);
        if (n > 0)
        {
            std::string out(static_cast<size_t>(n), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(sz), out.data(), n, nullptr, nullptr);
            if (!out.empty()) return out;
        }
    }
    return "Win11-Workstation";
#else
    char hostBuf[256]{};
    if (::gethostname(hostBuf, sizeof(hostBuf) - 1) == 0)
    {
        hostBuf[sizeof(hostBuf) - 1] = '\0';
        std::string host = TrimAscii(hostBuf);
#if defined(__APPLE__)
        constexpr std::string_view kLocalSuffix = ".local";
        if (host.size() > kLocalSuffix.size() &&
            ToLowerAscii(host.substr(host.size() - kLocalSuffix.size())) == kLocalSuffix)
        {
            host.resize(host.size() - kLocalSuffix.size());
        }
#endif
        if (!host.empty())
        {
            return host.substr(0, 64);
        }
    }
#if defined(__APPLE__)
    return "macOS-Workstation";
#else
    return "Linux-Workstation";
#endif
#endif
}

int ClampCloudAutoPushIntervalMin(int minutes)
{
    if (minutes <= 0) return kEdaSyncDefaultAutoPushMin;
    if (minutes < kEdaSyncMinAutoPushMin) return kEdaSyncMinAutoPushMin;
    if (minutes > kEdaSyncMaxAutoPushMin) return kEdaSyncMaxAutoPushMin;
    return minutes;
}

CloudSyncSettings LoadCloudSyncSettings(const std::filesystem::path& user_settings_dir)
{
    CloudSyncSettings cfg;
    cfg.device_label = DefaultCloudDeviceLabel();

    const std::string raw = ReadSmallTextFile(user_settings_dir / kSyncSettingsFilename);
    if (raw.empty()) return cfg;

    const nlohmann::json j = nlohmann::json::parse(raw, nullptr, false);
    if (!j.is_object()) return cfg;

    const int cfgVersion             = j.value("version", 1);
    cfg.auto_sync_enabled            = j.value("autoSyncEnabled", true);
    cfg.auto_push_interval_min       =
        (cfgVersion >= 2) ? ClampCloudAutoPushIntervalMin(j.value("autoPushIntervalMin", kEdaSyncDefaultAutoPushMin))
                          : kEdaSyncDefaultAutoPushMin;
    // Cloud -> local pull is strictly manual inside Account; local Save & Apply never triggers immediate cloud sync.
    cfg.sync_on_startup              = false;
    cfg.auto_push_on_change          = false;
    cfg.encryption_mode              = (j.value("encryptionMode", std::string("account_tls")) == "e2ee")
                                           ? CloudSyncEncryptionMode::E2eePassphrase
                                           : CloudSyncEncryptionMode::AccountTls;
    cfg.remember_passphrase_in_vault = j.value("rememberPassphraseInVault", true);
    if (j.contains("scopes") && j["scopes"].is_object())
    {
        const auto& sc          = j["scopes"];
        cfg.scopes.ui_prefs     = sc.value("uiPrefs", true);
        cfg.scopes.hotkeys      = sc.value("hotkeys", true);
        cfg.scopes.editor_prefs = sc.value("editorPrefs", true);
        cfg.scopes.ai_prompts   = sc.value("aiPrompts", true);
    }
    cfg.custom_sync_url            = TrimAscii(j.value("customSyncUrl", std::string()));
    const std::string dev          = TrimAscii(j.value("deviceLabel", std::string()));
    if (!dev.empty()) cfg.device_label = dev;
    cfg.last_synced_revision       = j.value("lastSyncedRevision", static_cast<int64_t>(0));
    cfg.last_synced_at_iso         = j.value("lastSyncedAtIso", std::string());
    cfg.last_synced_fingerprint    = j.value("lastSyncedFingerprint", std::string());
    cfg.last_synced_payload_sha256 = j.value("lastSyncedPayloadSha256", std::string());
    cfg.last_synced_content_hash   = j.value("lastSyncedContentHash", std::string());
    return cfg;
}

bool SaveCloudSyncSettings(const std::filesystem::path& user_settings_dir,
                           const CloudSyncSettings&     settings)
{
    // Strictly non-secret settings only (passphrase & token live in Win32 Credential Manager)
    const nlohmann::json j = {
        {"version", 2},
        {"autoSyncEnabled", settings.auto_sync_enabled},
        {"autoPushIntervalMin", ClampCloudAutoPushIntervalMin(settings.auto_push_interval_min)},
        {"syncOnStartup", false},
        {"autoPushOnChange", false},
        {"encryptionMode",
         settings.encryption_mode == CloudSyncEncryptionMode::E2eePassphrase ? "e2ee" : "account_tls"},
        {"rememberPassphraseInVault", settings.remember_passphrase_in_vault},
        {"scopes",
         {
             {"uiPrefs", settings.scopes.ui_prefs},
             {"hotkeys", settings.scopes.hotkeys},
             {"editorPrefs", settings.scopes.editor_prefs},
             {"aiPrompts", settings.scopes.ai_prompts},
         }},
        {"customSyncUrl", TrimAscii(settings.custom_sync_url)},
        {"deviceLabel",
         TrimAscii(settings.device_label).empty() ? DefaultCloudDeviceLabel() : TrimAscii(settings.device_label)},
        {"lastSyncedRevision", settings.last_synced_revision},
        {"lastSyncedAtIso", settings.last_synced_at_iso},
        {"lastSyncedFingerprint", settings.last_synced_fingerprint},
        {"lastSyncedPayloadSha256", settings.last_synced_payload_sha256},
        {"lastSyncedContentHash", settings.last_synced_content_hash},
    };
    return WriteSmallTextFile(user_settings_dir / kSyncSettingsFilename, j.dump(2) + "\n");
}

}  // namespace lixteen::cloud
