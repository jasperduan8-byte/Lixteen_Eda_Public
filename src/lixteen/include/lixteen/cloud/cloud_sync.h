#pragma once

#include "lixteen/cloud/cloud_account.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::cloud
{

inline constexpr const char* kEdaSyncPlainFormat          = "lixteen-eda-sync";
inline constexpr const char* kEdaSyncE2eeFormat           = "lixteen-e2ee-eda";
inline constexpr int         kEdaSyncEnvelopeVersion      = 1;
inline constexpr int         kEdaSyncMinPbkdf2Iterations  = 100000;
inline constexpr int         kEdaSyncDefaultPbkdf2Iters   = 210000;
inline constexpr size_t      kEdaSyncMinPassphraseLength  = 8;
inline constexpr size_t      kEdaSyncMaxEnvelopeBytes     = 2 * 1024 * 1024;  // 2 MB server cap

enum class CloudSyncEncryptionMode
{
    AccountTls     = 0,  ///< Default: direct HTTPS + Bearer Token sync without extra passphrase
    E2eePassphrase = 1   ///< Advanced: client-side PBKDF2-SHA256 + AES-256-GCM zero-knowledge E2EE
};

struct CloudSyncScopeFlags
{
    bool ui_prefs     = true;  ///< Themes, fonts, UX toggles, auto-save policy (no local dirs)
    bool hotkeys      = true;  ///< All custom hotkeys (lixteen_hotkeys.json)
    bool editor_prefs = true;  ///< Schematic + PCB editor settings & meander profiles
    bool ai_prompts   = true;  ///< AI quick commands, default model/effort, custom .md prompts (NO keys)
};

inline constexpr int         kEdaSyncDefaultAutoPushMin   = 60;  // Default: 1 hour periodic cloud backup
inline constexpr int         kEdaSyncMinAutoPushMin       = 15;
inline constexpr int         kEdaSyncMaxAutoPushMin       = 1440;

struct CloudSyncSettings
{
    bool                    auto_sync_enabled            = true;   ///< Periodic local->cloud auto-backup enabled
    int                     auto_push_interval_min       = kEdaSyncDefaultAutoPushMin; ///< Default 60 min (1 hour)
    bool                    sync_on_startup              = false;  ///< Deprecated/disabled: cloud->local pull is manual only
    bool                    auto_push_on_change          = false;  ///< Deprecated/disabled: Save & Apply never triggers immediate cloud sync
    CloudSyncEncryptionMode encryption_mode              = CloudSyncEncryptionMode::AccountTls;
    bool                    remember_passphrase_in_vault = true;
    CloudSyncScopeFlags     scopes;
    std::string             custom_sync_url;  ///< Empty => derive <account.origin>/api/eda-sync
    std::string             device_label;
    int64_t                 last_synced_revision         = 0;
    std::string             last_synced_at_iso;
    std::string             last_synced_fingerprint;
    std::string             last_synced_payload_sha256;
    std::string             last_synced_content_hash;    ///< Timestamp-free content digest for skip-unchanged periodic backup
};

struct EdaCustomPromptFile
{
    std::string domain;    ///< "review" | "mcp"
    std::string filename;  ///< Safe basename ending in .md
    std::string content;
};

struct EdaSyncPayload
{
    int                              schema_version = 1;
    std::string                      app            = "lixteen-eda";
    std::string                      exported_at_iso;
    std::string                      device_label;
    CloudSyncScopeFlags              scopes;
    std::string                      ui_prefs_json;   ///< Sanitized JSON object string
    std::string                      hotkeys_json;    ///< lixteen_hotkeys.json content
    std::string                      sch_prefs_json;  ///< Sanitized schematic prefs JSON object
    std::string                      pcb_prefs_json;  ///< Sanitized PCB prefs JSON object
    std::string                      ai_prefs_json;   ///< Sanitized AI endpoint prefs (NEVER keys)
    std::vector<EdaCustomPromptFile> custom_prompts;
};

struct EdaSyncEnvelope
{
    std::string format;
    int         version            = kEdaSyncEnvelopeVersion;
    bool        encrypted          = false;
    std::string kdf;
    int         iterations         = 0;
    std::string cipher;
    std::string salt_base64;
    std::string iv_base64;
    std::string ciphertext_base64;
    std::string payload_json;  ///< Used when encrypted == false
    std::string payload_sha256_hex;
    std::string device_label;
    std::string exported_at_iso;
    int64_t     revision           = 0;
};

enum class CloudSyncStatusKind
{
    Ok = 0,
    NotLoggedIn,
    NetworkError,
    Unauthorized,
    NotFound,
    Conflict,
    PassphraseRequired,
    DecryptFailed,
    IntegrityError,
    InvalidPayload,
    ServerError
};

struct CloudSyncOpResult
{
    bool                          ok          = false;
    CloudSyncStatusKind           status      = CloudSyncStatusKind::Ok;
    int                           http_status = 0;
    std::string                   message;
    int64_t                       remote_revision = 0;
    std::string                   remote_device_label;
    std::string                   remote_exported_at_iso;
    std::string                   fingerprint;
    std::string                   payload_sha256_hex;
    std::string                   envelope_json;
    bool                          remote_encrypted = false;
    std::optional<EdaSyncPayload> payload;
};

// -----------------------------------------------------------------------------
// Cryptographic primitives (Windows CNG BCrypt — zero external crypto deps)
// -----------------------------------------------------------------------------

std::string ComputeSha256Hex(std::string_view data);
std::string Base64Encode(const std::vector<std::uint8_t>& bytes);
bool        Base64Decode(std::string_view b64, std::vector<std::uint8_t>& out_bytes);

bool CryptoRandomBytes(std::uint8_t* out_buf, size_t len);

bool CryptoPbkdf2Sha256(std::string_view                 passphrase,
                        const std::vector<std::uint8_t>& salt,
                        int                              iterations,
                        std::vector<std::uint8_t>&       out_key_32);

bool CryptoAes256GcmEncrypt(const std::vector<std::uint8_t>& key_32,
                            const std::vector<std::uint8_t>& iv_12,
                            std::string_view                 aad,
                            std::string_view                 plaintext,
                            std::vector<std::uint8_t>&       out_cipher_plus_tag_16);

bool CryptoAes256GcmDecrypt(const std::vector<std::uint8_t>& key_32,
                            const std::vector<std::uint8_t>& iv_12,
                            std::string_view                 aad,
                            const std::vector<std::uint8_t>& cipher_plus_tag_16,
                            std::string&                     out_plaintext);

// -----------------------------------------------------------------------------
// Payload sanitization & serialization (strict secret / machine-path stripping)
// -----------------------------------------------------------------------------

std::string    SanitizeUiPrefsJsonForSync(std::string_view raw_json);
std::string    SanitizeAiPrefsJsonForSync(std::string_view raw_json);
std::string    SanitizeEditorPrefsJsonForSync(std::string_view raw_json);
bool           IsSafeCustomPromptFilename(std::string_view filename);
EdaSyncPayload SanitizeEdaSyncPayload(const EdaSyncPayload& payload);

std::string SerializeEdaSyncPayloadJson(const EdaSyncPayload& payload);
std::string ComputeEdaSyncPayloadContentHash(const EdaSyncPayload& payload);
bool        ParseEdaSyncPayloadJson(std::string_view raw_json,
                                    EdaSyncPayload&  out_payload,
                                    std::string*     err_out = nullptr);

// -----------------------------------------------------------------------------
// Envelope pack / unpack (auto-supports both plain AccountTls & E2EE AES-GCM)
// -----------------------------------------------------------------------------

std::string ComputeEnvelopeFingerprint(const EdaSyncEnvelope& envelope);

bool BuildPlainEdaSyncEnvelope(const EdaSyncPayload& payload,
                               EdaSyncEnvelope&      out_envelope,
                               int64_t               revision = 0,
                               std::string*          err_out  = nullptr);

bool EncryptEdaSyncEnvelope(const EdaSyncPayload& payload,
                            std::string_view      passphrase,
                            EdaSyncEnvelope&      out_envelope,
                            int64_t               revision   = 0,
                            int                   iterations = kEdaSyncDefaultPbkdf2Iters,
                            std::string*          err_out    = nullptr);

std::string SerializeEdaSyncEnvelopeJson(const EdaSyncEnvelope& envelope);
bool        ParseEdaSyncEnvelopeJson(std::string_view raw_json,
                                     EdaSyncEnvelope& out_envelope,
                                     std::string*     err_out = nullptr);

bool UnpackEdaSyncEnvelope(const EdaSyncEnvelope& envelope,
                           std::string_view       passphrase_if_encrypted,
                           EdaSyncPayload&        out_payload,
                           CloudSyncStatusKind*   out_status = nullptr,
                           std::string*           err_out    = nullptr);

// -----------------------------------------------------------------------------
// Online sync client (GET / PUT {origin}/api/eda-sync)
// -----------------------------------------------------------------------------

CloudSyncOpResult PushEdaSyncOnline(std::string_view        sync_url,
                                    std::string_view        bearer_token,
                                    const EdaSyncPayload&   payload,
                                    CloudSyncEncryptionMode encryption_mode,
                                    std::string_view        passphrase_if_e2ee = {},
                                    int64_t                 expected_revision  = -1,
                                    bool                    force_overwrite    = false);

CloudSyncOpResult PullEdaSyncOnline(std::string_view sync_url,
                                    std::string_view bearer_token,
                                    std::string_view passphrase_if_encrypted = {});

// -----------------------------------------------------------------------------
// Local sync metadata & preferences persistence (zero secrets)
// -----------------------------------------------------------------------------

int               ClampCloudAutoPushIntervalMin(int minutes);
std::string       DefaultCloudDeviceLabel();
CloudSyncSettings LoadCloudSyncSettings(const std::filesystem::path& user_settings_dir);
bool              SaveCloudSyncSettings(const std::filesystem::path& user_settings_dir,
                                        const CloudSyncSettings&     settings);

}  // namespace lixteen::cloud
