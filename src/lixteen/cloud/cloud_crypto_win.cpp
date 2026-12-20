#include "lixteen/cloud/cloud_sync.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace lixteen::cloud
{
namespace
{

constexpr char kBase64Table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int Base64DecodeChar(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

#ifdef _WIN32
struct ScopedAlgHandle
{
    BCRYPT_ALG_HANDLE h = nullptr;
    ~ScopedAlgHandle()
    {
        if (h) ::BCryptCloseAlgorithmProvider(h, 0);
    }
};

struct ScopedHashHandle
{
    BCRYPT_HASH_HANDLE h = nullptr;
    ~ScopedHashHandle()
    {
        if (h) ::BCryptDestroyHash(h);
    }
};

struct ScopedKeyHandle
{
    BCRYPT_KEY_HANDLE h = nullptr;
    ~ScopedKeyHandle()
    {
        if (h) ::BCryptDestroyKey(h);
    }
};
#endif

}  // namespace

std::string Base64Encode(const std::vector<std::uint8_t>& bytes)
{
    if (bytes.empty()) return {};
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= bytes.size())
    {
        const std::uint32_t v = (static_cast<std::uint32_t>(bytes[i]) << 16) |
                                (static_cast<std::uint32_t>(bytes[i + 1]) << 8) |
                                static_cast<std::uint32_t>(bytes[i + 2]);
        out.push_back(kBase64Table[(v >> 18) & 0x3F]);
        out.push_back(kBase64Table[(v >> 12) & 0x3F]);
        out.push_back(kBase64Table[(v >> 6) & 0x3F]);
        out.push_back(kBase64Table[v & 0x3F]);
        i += 3;
    }
    const size_t rem = bytes.size() - i;
    if (rem == 1)
    {
        const std::uint32_t v = static_cast<std::uint32_t>(bytes[i]) << 16;
        out.push_back(kBase64Table[(v >> 18) & 0x3F]);
        out.push_back(kBase64Table[(v >> 12) & 0x3F]);
        out.push_back('=');
        out.push_back('=');
    }
    else if (rem == 2)
    {
        const std::uint32_t v = (static_cast<std::uint32_t>(bytes[i]) << 16) |
                                (static_cast<std::uint32_t>(bytes[i + 1]) << 8);
        out.push_back(kBase64Table[(v >> 18) & 0x3F]);
        out.push_back(kBase64Table[(v >> 12) & 0x3F]);
        out.push_back(kBase64Table[(v >> 6) & 0x3F]);
        out.push_back('=');
    }
    return out;
}

bool Base64Decode(std::string_view b64, std::vector<std::uint8_t>& out_bytes)
{
    out_bytes.clear();
    std::string clean;
    clean.reserve(b64.size());
    for (unsigned char ch : b64)
    {
        if (std::isspace(ch)) continue;
        clean.push_back(static_cast<char>(ch));
    }
    if (clean.empty()) return true;
    if ((clean.size() % 4) != 0) return false;

    out_bytes.reserve((clean.size() / 4) * 3);
    for (size_t i = 0; i < clean.size(); i += 4)
    {
        const bool pad2 = (clean[i + 2] == '=');
        const bool pad3 = (clean[i + 3] == '=');
        if (pad2 && !pad3) return false;
        if ((pad2 || pad3) && (i + 4 != clean.size())) return false;

        const int v0 = Base64DecodeChar(static_cast<unsigned char>(clean[i]));
        const int v1 = Base64DecodeChar(static_cast<unsigned char>(clean[i + 1]));
        const int v2 = pad2 ? 0 : Base64DecodeChar(static_cast<unsigned char>(clean[i + 2]));
        const int v3 = pad3 ? 0 : Base64DecodeChar(static_cast<unsigned char>(clean[i + 3]));
        if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0)
        {
            out_bytes.clear();
            return false;
        }
        const std::uint32_t triple = (static_cast<std::uint32_t>(v0) << 18) |
                                     (static_cast<std::uint32_t>(v1) << 12) |
                                     (static_cast<std::uint32_t>(v2) << 6) |
                                     static_cast<std::uint32_t>(v3);
        out_bytes.push_back(static_cast<std::uint8_t>((triple >> 16) & 0xFF));
        if (!pad2)
        {
            out_bytes.push_back(static_cast<std::uint8_t>((triple >> 8) & 0xFF));
        }
        if (!pad3)
        {
            out_bytes.push_back(static_cast<std::uint8_t>(triple & 0xFF));
        }
    }
    return true;
}

std::string ComputeSha256Hex(std::string_view data)
{
#ifdef _WIN32
    ScopedAlgHandle alg;
    if (!NT_SUCCESS(::BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
    {
        return {};
    }
    ScopedHashHandle hash;
    if (!NT_SUCCESS(::BCryptCreateHash(alg.h, &hash.h, nullptr, 0, nullptr, 0, 0)))
    {
        return {};
    }
    if (!data.empty())
    {
        auto* ptr = reinterpret_cast<PUCHAR>(const_cast<char*>(data.data()));
        if (!NT_SUCCESS(::BCryptHashData(hash.h, ptr, static_cast<ULONG>(data.size()), 0)))
        {
            return {};
        }
    }
    std::array<std::uint8_t, 32> digest{};
    if (!NT_SUCCESS(::BCryptFinishHash(hash.h, digest.data(), static_cast<ULONG>(digest.size()), 0)))
    {
        return {};
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string           hex;
    hex.reserve(64);
    for (std::uint8_t b : digest)
    {
        hex.push_back(kHex[(b >> 4) & 0x0F]);
        hex.push_back(kHex[b & 0x0F]);
    }
    return hex;
#else
    (void)data;
    return {};
#endif
}

bool CryptoRandomBytes(std::uint8_t* out_buf, size_t len)
{
    if (len == 0) return true;
    if (!out_buf) return false;
#ifdef _WIN32
    return NT_SUCCESS(::BCryptGenRandom(
        nullptr, out_buf, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#else
    return false;
#endif
}

bool CryptoPbkdf2Sha256(std::string_view                 passphrase,
                        const std::vector<std::uint8_t>& salt,
                        int                              iterations,
                        std::vector<std::uint8_t>&       out_key_32)
{
    out_key_32.clear();
    if (passphrase.empty() || salt.empty() || iterations < 1) return false;
#ifdef _WIN32
    ScopedAlgHandle alg;
    if (!NT_SUCCESS(::BCryptOpenAlgorithmProvider(
            &alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG)))
    {
        return false;
    }
    out_key_32.assign(32, 0);
    auto* pwdPtr  = reinterpret_cast<PUCHAR>(const_cast<char*>(passphrase.data()));
    auto* saltPtr = const_cast<PUCHAR>(salt.data());
    const NTSTATUS st = ::BCryptDeriveKeyPBKDF2(
        alg.h,
        pwdPtr,
        static_cast<ULONG>(passphrase.size()),
        saltPtr,
        static_cast<ULONG>(salt.size()),
        static_cast<ULONGLONG>(iterations),
        out_key_32.data(),
        static_cast<ULONG>(out_key_32.size()),
        0);
    if (!NT_SUCCESS(st))
    {
        out_key_32.clear();
        return false;
    }
    return true;
#else
    (void)passphrase;
    (void)salt;
    (void)iterations;
    return false;
#endif
}

bool CryptoAes256GcmEncrypt(const std::vector<std::uint8_t>& key_32,
                            const std::vector<std::uint8_t>& iv_12,
                            std::string_view                 aad,
                            std::string_view                 plaintext,
                            std::vector<std::uint8_t>&       out_cipher_plus_tag_16)
{
    out_cipher_plus_tag_16.clear();
    if (key_32.size() != 32 || iv_12.size() != 12) return false;
#ifdef _WIN32
    ScopedAlgHandle alg;
    if (!NT_SUCCESS(::BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_AES_ALGORITHM, nullptr, 0)))
    {
        return false;
    }
    wchar_t gcmMode[] = BCRYPT_CHAIN_MODE_GCM;
    if (!NT_SUCCESS(::BCryptSetProperty(
            alg.h, BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(gcmMode), sizeof(gcmMode), 0)))
    {
        return false;
    }
    ScopedKeyHandle key;
    if (!NT_SUCCESS(::BCryptGenerateSymmetricKey(
            alg.h, &key.h, nullptr, 0,
            const_cast<PUCHAR>(key_32.data()), static_cast<ULONG>(key_32.size()), 0)))
    {
        return false;
    }

    std::array<std::uint8_t, 16> tag{};
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
    BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
    authInfo.pbNonce = const_cast<PUCHAR>(iv_12.data());
    authInfo.cbNonce = static_cast<ULONG>(iv_12.size());
    if (!aad.empty())
    {
        authInfo.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(aad.data()));
        authInfo.cbAuthData = static_cast<ULONG>(aad.size());
    }
    authInfo.pbTag = tag.data();
    authInfo.cbTag = static_cast<ULONG>(tag.size());

    std::vector<std::uint8_t> cipher(plaintext.size());
    std::uint8_t              dummyIn  = 0;
    std::uint8_t              dummyOut = 0;
    PUCHAR                    inPtr    = plaintext.empty()
                                             ? &dummyIn
                                             : reinterpret_cast<PUCHAR>(const_cast<char*>(plaintext.data()));
    PUCHAR                    outPtr   = cipher.empty() ? &dummyOut : cipher.data();
    ULONG                     cbOut    = 0;

    const NTSTATUS st = ::BCryptEncrypt(
        key.h,
        inPtr,
        static_cast<ULONG>(plaintext.size()),
        &authInfo,
        nullptr,
        0,
        outPtr,
        static_cast<ULONG>(cipher.size()),
        &cbOut,
        0);
    if (!NT_SUCCESS(st)) return false;

    cipher.resize(cbOut);
    out_cipher_plus_tag_16.reserve(cipher.size() + tag.size());
    out_cipher_plus_tag_16.insert(out_cipher_plus_tag_16.end(), cipher.begin(), cipher.end());
    out_cipher_plus_tag_16.insert(out_cipher_plus_tag_16.end(), tag.begin(), tag.end());
    return true;
#else
    (void)aad;
    (void)plaintext;
    return false;
#endif
}

bool CryptoAes256GcmDecrypt(const std::vector<std::uint8_t>& key_32,
                            const std::vector<std::uint8_t>& iv_12,
                            std::string_view                 aad,
                            const std::vector<std::uint8_t>& cipher_plus_tag_16,
                            std::string&                     out_plaintext)
{
    out_plaintext.clear();
    if (key_32.size() != 32 || iv_12.size() != 12 || cipher_plus_tag_16.size() < 16)
    {
        return false;
    }
#ifdef _WIN32
    ScopedAlgHandle alg;
    if (!NT_SUCCESS(::BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_AES_ALGORITHM, nullptr, 0)))
    {
        return false;
    }
    wchar_t gcmMode[] = BCRYPT_CHAIN_MODE_GCM;
    if (!NT_SUCCESS(::BCryptSetProperty(
            alg.h, BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(gcmMode), sizeof(gcmMode), 0)))
    {
        return false;
    }
    ScopedKeyHandle key;
    if (!NT_SUCCESS(::BCryptGenerateSymmetricKey(
            alg.h, &key.h, nullptr, 0,
            const_cast<PUCHAR>(key_32.data()), static_cast<ULONG>(key_32.size()), 0)))
    {
        return false;
    }

    const size_t                 cipherLen = cipher_plus_tag_16.size() - 16;
    std::array<std::uint8_t, 16> tag{};
    std::memcpy(tag.data(), cipher_plus_tag_16.data() + cipherLen, 16);

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
    BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
    authInfo.pbNonce = const_cast<PUCHAR>(iv_12.data());
    authInfo.cbNonce = static_cast<ULONG>(iv_12.size());
    if (!aad.empty())
    {
        authInfo.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(aad.data()));
        authInfo.cbAuthData = static_cast<ULONG>(aad.size());
    }
    authInfo.pbTag = tag.data();
    authInfo.cbTag = static_cast<ULONG>(tag.size());

    std::string  plain(cipherLen, '\0');
    std::uint8_t dummyIn  = 0;
    std::uint8_t dummyOut = 0;
    PUCHAR       inPtr    = cipherLen == 0
                                ? &dummyIn
                                : const_cast<PUCHAR>(cipher_plus_tag_16.data());
    PUCHAR       outPtr   = cipherLen == 0
                                ? &dummyOut
                                : reinterpret_cast<PUCHAR>(plain.data());
    ULONG        cbOut    = 0;

    const NTSTATUS st = ::BCryptDecrypt(
        key.h,
        inPtr,
        static_cast<ULONG>(cipherLen),
        &authInfo,
        nullptr,
        0,
        outPtr,
        static_cast<ULONG>(cipherLen),
        &cbOut,
        0);
    if (!NT_SUCCESS(st))
    {
        return false;
    }
    plain.resize(cbOut);
    out_plaintext = std::move(plain);
    return true;
#else
    (void)aad;
    return false;
#endif
}

}  // namespace lixteen::cloud
