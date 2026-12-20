#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lixteen::cloud
{

inline constexpr const char* kDefaultCloudAccountOrigin = "https://lixteen.com";
inline constexpr const char* kCloudAccountRpcPath       = "/api/account/client";
inline constexpr const char* kCloudEdaSyncPath          = "/api/eda-sync";
inline constexpr int         kCloudAccountOtpLength       = 6;
inline constexpr size_t      kCloudPasswordMinLength      = 6;
inline constexpr size_t      kCloudPasswordMaxLength      = 128;
inline constexpr size_t      kCloudProfileNameMaxLength   = 24;
inline constexpr size_t      kMaxCloudAvatarDataUrlLength = 65536;

struct CloudAvatarPreset
{
    const char*   id;
    const char*   label_zh;
    std::uint32_t start_rgb;  ///< 0xRRGGBB gradient start
    std::uint32_t end_rgb;    ///< 0xRRGGBB gradient end
};

enum class CloudAccountOtpType
{
    SignIn = 0,
    EmailVerification,
    ForgetPassword
};

struct CloudAccountUser
{
    std::string id;
    std::string email;
    std::string name;
    std::string image;  ///< Empty | "preset:<id>" | safe "data:image/(png|jpeg|webp);base64,..."
    bool        email_verified     = false;
    bool        two_factor_enabled = false;
};

struct CloudAccountSession
{
    std::string      origin = kDefaultCloudAccountOrigin;
    std::string      session_token;
    CloudAccountUser user;
    std::string      updated_at_iso;
};

struct CloudAccountRpcResponse
{
    bool                            ok     = false;
    int                             status = 0;
    std::string                     code;
    std::string                     message;
    std::optional<CloudAccountUser> user;
    std::string                     session_token;
    bool                            requires_verification = false;
    bool                            two_factor_required   = false;
    std::string                     two_factor_cookie;
    bool                            has_enabled = false;
    bool                            enabled     = false;
    bool                            configured  = false;
};

struct CloudHttpRequest
{
    std::string                                     method       = "POST";
    std::string                                     url;
    std::string                                     bearer_token;
    std::string                                     body;
    std::string                                     content_type = "application/json";
    std::vector<std::pair<std::string, std::string>> extra_headers;
    int                                             timeout_ms   = 15000;
};

struct CloudHttpResponse
{
    bool        transport_ok = false;
    int         http_status  = 0;
    std::string body;
    std::string etag;
    std::string server_revision;
    std::string error_message;
};

using CloudHttpTransportFn = std::function<CloudHttpResponse(const CloudHttpRequest&)>;

// -----------------------------------------------------------------------------
// URL, email, OTP & password validation (aligned 1:1 with Lixteen Browser)
// -----------------------------------------------------------------------------

bool ResolveCloudAccountOrigin(std::string_view raw,
                               std::string&     out_origin,
                               std::string*     err_out = nullptr);

bool IsAllowedCloudEndpointUrl(std::string_view raw,
                               std::string&     out_normalized_url,
                               std::string*     err_out = nullptr);

std::string ResolveCloudAccountRpcUrl(std::string_view origin = {});
std::string ResolveCloudEdaSyncUrl(std::string_view origin = {});

bool        IsValidCloudEmail(std::string_view email);
std::string NormalizeCloudOtp(std::string_view raw);
std::string ValidateCloudPassword(std::string_view password);
std::string ValidateCloudPasswordPair(std::string_view first, std::string_view second);
std::string MaskCloudEmail(std::string_view email);
std::string FormatCurrentUtcIso8601();

// 8 curated gradient presets matching Lixteen_Web and Lixteen_Browser 1:1
const std::vector<CloudAvatarPreset>& CloudAvatarPresets();
const CloudAvatarPreset*              ResolveCloudAvatarPreset(std::string_view value);
bool                                  IsSafeCloudAvatarDataUrl(std::string_view value);
bool                                  IsValidCloudAvatarValue(std::string_view value);
std::string                           ExtractAvatarInitialUtf8(std::string_view display_name,
                                                               std::string_view email);
std::string                           TruncateUtf8Codepoints(std::string_view utf8, size_t max_codepoints);

// -----------------------------------------------------------------------------
// JSON-RPC payload builders & parser for POST /api/account/client
// -----------------------------------------------------------------------------

std::string BuildCloudRegisterPayloadJson(std::string_view email,
                                          std::string_view password,
                                          std::string_view name = {});
std::string BuildCloudSendOtpPayloadJson(std::string_view email, CloudAccountOtpType type);
std::string BuildCloudVerifyEmailPayloadJson(std::string_view email, std::string_view otp);
std::string BuildCloudLoginPasswordPayloadJson(std::string_view email, std::string_view password);
std::string BuildCloudLoginOtpPayloadJson(std::string_view email, std::string_view otp);
std::string BuildCloudVerifyTwoFactorPayloadJson(std::string_view code,
                                                 std::string_view two_factor_cookie);
std::string BuildCloudResendTwoFactorPayloadJson(std::string_view two_factor_cookie);
std::string BuildCloudResetPasswordPayloadJson(std::string_view email,
                                               std::string_view otp,
                                               std::string_view new_password);
std::string BuildCloudChangePasswordOtpPayloadJson(std::string_view otp,
                                                   std::string_view new_password);
std::string BuildCloudChangePasswordPayloadJson(std::string_view current_password,
                                                std::string_view new_password);
std::string BuildCloudUpdateProfilePayloadJson(std::optional<std::string_view> name,
                                               std::optional<std::string_view> image);
std::string BuildCloudSessionCheckPayloadJson();
std::string BuildCloudSendChangePasswordOtpPayloadJson();
std::string BuildCloudSignOutPayloadJson();

CloudAccountRpcResponse ParseCloudAccountRpcResponse(std::string_view raw_text,
                                                     int              fallback_http_status = 0);

// -----------------------------------------------------------------------------
// HTTPS transport (WinHTTP on Windows) + deterministic test hook
// -----------------------------------------------------------------------------

CloudHttpResponse ExecuteCloudHttpRequest(const CloudHttpRequest& request);

CloudAccountRpcResponse InvokeCloudAccountRpc(std::string_view origin,
                                              std::string_view bearer_token,
                                              std::string_view payload_json);

class ScopedCloudHttpTransportOverride
{
public:
    explicit ScopedCloudHttpTransportOverride(CloudHttpTransportFn fn);
    ~ScopedCloudHttpTransportOverride();
    ScopedCloudHttpTransportOverride(const ScopedCloudHttpTransportOverride&) = delete;
    ScopedCloudHttpTransportOverride& operator=(const ScopedCloudHttpTransportOverride&) = delete;

private:
    CloudHttpTransportFn m_prev;
};

// -----------------------------------------------------------------------------
// Secure local session persistence:
//   - session_token & optional E2EE sync passphrase: Win32 Credential Manager ONLY
//   - non-secret profile metadata: <user_settings_dir>/lixteen_cloud_account.json
// -----------------------------------------------------------------------------

bool SaveCloudAccountSession(const std::filesystem::path& user_settings_dir,
                             const CloudAccountSession&   session,
                             std::string*                 err_out = nullptr);

bool LoadCloudAccountSession(const std::filesystem::path& user_settings_dir,
                             CloudAccountSession&         out_session);

void ClearCloudAccountSession(const std::filesystem::path& user_settings_dir);

bool SaveCloudSyncPassphraseToVault(std::string_view passphrase, std::string* err_out = nullptr);
bool LoadCloudSyncPassphraseFromVault(std::string& out_passphrase);
void ClearCloudSyncPassphraseFromVault();

class ScopedCloudCredentialPrefixOverride
{
public:
    explicit ScopedCloudCredentialPrefixOverride(std::string_view prefix);
    ~ScopedCloudCredentialPrefixOverride();
    ScopedCloudCredentialPrefixOverride(const ScopedCloudCredentialPrefixOverride&) = delete;
    ScopedCloudCredentialPrefixOverride& operator=(const ScopedCloudCredentialPrefixOverride&) = delete;

private:
    std::string m_prev;
};

}  // namespace lixteen::cloud
