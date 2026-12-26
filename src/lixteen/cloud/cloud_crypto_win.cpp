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
#else
#if defined(__APPLE__)
#include <CommonCrypto/CommonCryptor.h>
#include <CommonCrypto/CommonDigest.h>
#include <CommonCrypto/CommonKeyDerivation.h>
#include <Security/SecRandom.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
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
#else
void SecureZeroBytes(void* ptr, size_t len) noexcept
{
    volatile unsigned char* p = static_cast<volatile unsigned char*>(ptr);
    while (len--)
    {
        *p++ = 0;
    }
}

std::uint32_t ReadBe32(const std::uint8_t* p) noexcept
{
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

void WriteBe32(std::uint8_t* p, std::uint32_t v) noexcept
{
    p[0] = static_cast<std::uint8_t>((v >> 24) & 0xFF);
    p[1] = static_cast<std::uint8_t>((v >> 16) & 0xFF);
    p[2] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
    p[3] = static_cast<std::uint8_t>(v & 0xFF);
}

std::uint64_t ReadBe64(const std::uint8_t* p) noexcept
{
    return (static_cast<std::uint64_t>(ReadBe32(p)) << 32) |
           static_cast<std::uint64_t>(ReadBe32(p + 4));
}

void WriteBe64(std::uint8_t* p, std::uint64_t v) noexcept
{
    WriteBe32(p, static_cast<std::uint32_t>((v >> 32) & 0xFFFFFFFFULL));
    WriteBe32(p + 4, static_cast<std::uint32_t>(v & 0xFFFFFFFFULL));
}

#if !defined(__APPLE__)
// Portable FIPS 180-4 SHA-256 (used on Linux/non-Apple POSIX)
class PortableSha256
{
public:
    PortableSha256() { Reset(); }

    void Reset()
    {
        m_state[0] = 0x6a09e667U;
        m_state[1] = 0xbb67ae85U;
        m_state[2] = 0x3c6ef372U;
        m_state[3] = 0xa54ff53aU;
        m_state[4] = 0x510e527fU;
        m_state[5] = 0x9b05688cU;
        m_state[6] = 0x1f83d9abU;
        m_state[7] = 0x5be0cd19U;
        m_bitLen   = 0;
        m_bufLen   = 0;
    }

    void Update(const std::uint8_t* data, size_t len)
    {
        for (size_t i = 0; i < len; ++i)
        {
            m_buf[m_bufLen++] = data[i];
            if (m_bufLen == 64)
            {
                Transform(m_buf.data());
                m_bitLen += 512;
                m_bufLen = 0;
            }
        }
    }

    std::array<std::uint8_t, 32> Final()
    {
        const std::uint64_t totalBits = m_bitLen + static_cast<std::uint64_t>(m_bufLen) * 8ULL;
        m_buf[m_bufLen++] = 0x80;
        if (m_bufLen > 56)
        {
            while (m_bufLen < 64) m_buf[m_bufLen++] = 0;
            Transform(m_buf.data());
            m_bufLen = 0;
        }
        while (m_bufLen < 56) m_buf[m_bufLen++] = 0;
        WriteBe64(m_buf.data() + 56, totalBits);
        Transform(m_buf.data());

        std::array<std::uint8_t, 32> out{};
        for (size_t i = 0; i < 8; ++i)
        {
            WriteBe32(out.data() + i * 4, m_state[i]);
        }
        SecureZeroBytes(m_buf.data(), m_buf.size());
        SecureZeroBytes(m_state.data(), sizeof(m_state));
        return out;
    }

private:
    static constexpr std::uint32_t Rotr(std::uint32_t x, unsigned n) noexcept
    {
        return (x >> n) | (x << (32 - n));
    }

    void Transform(const std::uint8_t block[64])
    {
        static constexpr std::uint32_t kK[64] = {
            0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
            0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
            0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
            0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
            0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
            0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
            0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
            0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
        };
        std::uint32_t w[64]{};
        for (size_t i = 0; i < 16; ++i)
        {
            w[i] = ReadBe32(block + i * 4);
        }
        for (size_t i = 16; i < 64; ++i)
        {
            const std::uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i]                   = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = m_state[0];
        std::uint32_t b = m_state[1];
        std::uint32_t c = m_state[2];
        std::uint32_t d = m_state[3];
        std::uint32_t e = m_state[4];
        std::uint32_t f = m_state[5];
        std::uint32_t g = m_state[6];
        std::uint32_t h = m_state[7];
        for (size_t i = 0; i < 64; ++i)
        {
            const std::uint32_t S1    = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
            const std::uint32_t ch    = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + S1 + ch + kK[i] + w[i];
            const std::uint32_t S0    = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
            const std::uint32_t maj   = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        m_state[0] += a;
        m_state[1] += b;
        m_state[2] += c;
        m_state[3] += d;
        m_state[4] += e;
        m_state[5] += f;
        m_state[6] += g;
        m_state[7] += h;
        SecureZeroBytes(w, sizeof(w));
    }

    std::array<std::uint32_t, 8> m_state{};
    std::array<std::uint8_t, 64> m_buf{};
    std::uint64_t                m_bitLen = 0;
    size_t                       m_bufLen = 0;
};

std::array<std::uint8_t, 32> PortableHmacSha256(const std::uint8_t* key,
                                                size_t              key_len,
                                                const std::uint8_t* msg,
                                                size_t              msg_len,
                                                const std::uint8_t* msg2 = nullptr,
                                                size_t              msg2_len = 0)
{
    std::array<std::uint8_t, 64> keyBlock{};
    if (key_len > 64)
    {
        PortableSha256 h;
        h.Update(key, key_len);
        const auto digest = h.Final();
        std::memcpy(keyBlock.data(), digest.data(), digest.size());
    }
    else if (key_len > 0)
    {
        std::memcpy(keyBlock.data(), key, key_len);
    }

    std::array<std::uint8_t, 64> ipad{};
    std::array<std::uint8_t, 64> opad{};
    for (size_t i = 0; i < 64; ++i)
    {
        ipad[i] = static_cast<std::uint8_t>(keyBlock[i] ^ 0x36);
        opad[i] = static_cast<std::uint8_t>(keyBlock[i] ^ 0x5c);
    }

    PortableSha256 inner;
    inner.Update(ipad.data(), ipad.size());
    if (msg && msg_len > 0) inner.Update(msg, msg_len);
    if (msg2 && msg2_len > 0) inner.Update(msg2, msg2_len);
    const auto innerDigest = inner.Final();

    PortableSha256 outer;
    outer.Update(opad.data(), opad.size());
    outer.Update(innerDigest.data(), innerDigest.size());
    const auto out = outer.Final();

    SecureZeroBytes(keyBlock.data(), keyBlock.size());
    SecureZeroBytes(ipad.data(), ipad.size());
    SecureZeroBytes(opad.data(), opad.size());
    return out;
}

// Portable FIPS 197 AES-256 block cipher (used on Linux/non-Apple POSIX)
class Aes256BlockCipher
{
public:
    bool Init(const std::uint8_t key32[32])
    {
        static constexpr std::uint8_t kRcon[8] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40};
        for (size_t i = 0; i < 8; ++i)
        {
            m_rk[i] = ReadBe32(key32 + i * 4);
        }
        for (size_t i = 8; i < 60; ++i)
        {
            std::uint32_t temp = m_rk[i - 1];
            if ((i % 8) == 0)
            {
                temp = SubWord((temp << 8) | (temp >> 24)) ^
                       (static_cast<std::uint32_t>(kRcon[i / 8]) << 24);
            }
            else if ((i % 8) == 4)
            {
                temp = SubWord(temp);
            }
            m_rk[i] = m_rk[i - 8] ^ temp;
        }
        return true;
    }

    ~Aes256BlockCipher()
    {
        SecureZeroBytes(m_rk.data(), sizeof(m_rk));
    }

    bool EncryptBlock(const std::uint8_t in[16], std::uint8_t out[16]) const
    {
        std::array<std::uint8_t, 16> s{};
        std::memcpy(s.data(), in, 16);
        AddRoundKey(s, 0);
        for (size_t round = 1; round <= 14; ++round)
        {
            for (auto& b : s) b = kSbox[b];
            // ShiftRows on column-major 4x4 state
            std::uint8_t t = s[1];
            s[1]  = s[5];
            s[5]  = s[9];
            s[9]  = s[13];
            s[13] = t;
            std::swap(s[2], s[10]);
            std::swap(s[6], s[14]);
            t     = s[15];
            s[15] = s[11];
            s[11] = s[7];
            s[7]  = s[3];
            s[3]  = t;
            if (round < 14)
            {
                for (size_t c = 0; c < 4; ++c)
                {
                    const std::uint8_t a0 = s[4 * c + 0];
                    const std::uint8_t a1 = s[4 * c + 1];
                    const std::uint8_t a2 = s[4 * c + 2];
                    const std::uint8_t a3 = s[4 * c + 3];
                    const std::uint8_t x  = static_cast<std::uint8_t>(a0 ^ a1 ^ a2 ^ a3);
                    s[4 * c + 0] = static_cast<std::uint8_t>(a0 ^ x ^ Xtime(static_cast<std::uint8_t>(a0 ^ a1)));
                    s[4 * c + 1] = static_cast<std::uint8_t>(a1 ^ x ^ Xtime(static_cast<std::uint8_t>(a1 ^ a2)));
                    s[4 * c + 2] = static_cast<std::uint8_t>(a2 ^ x ^ Xtime(static_cast<std::uint8_t>(a2 ^ a3)));
                    s[4 * c + 3] = static_cast<std::uint8_t>(a3 ^ x ^ Xtime(static_cast<std::uint8_t>(a3 ^ a0)));
                }
            }
            AddRoundKey(s, round);
        }
        std::memcpy(out, s.data(), 16);
        SecureZeroBytes(s.data(), s.size());
        return true;
    }

private:
    static constexpr std::uint8_t kSbox[256] = {
        0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
        0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
        0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
        0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
        0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
        0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
        0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
        0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
        0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
        0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
        0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
        0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
        0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
        0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
        0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
        0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
    };

    static constexpr std::uint8_t Xtime(std::uint8_t b) noexcept
    {
        return static_cast<std::uint8_t>((b << 1) ^ ((b & 0x80U) ? 0x1BU : 0x00U));
    }

    static constexpr std::uint32_t SubWord(std::uint32_t w) noexcept
    {
        return (static_cast<std::uint32_t>(kSbox[(w >> 24) & 0xFF]) << 24) |
               (static_cast<std::uint32_t>(kSbox[(w >> 16) & 0xFF]) << 16) |
               (static_cast<std::uint32_t>(kSbox[(w >> 8) & 0xFF]) << 8) |
               static_cast<std::uint32_t>(kSbox[w & 0xFF]);
    }

    void AddRoundKey(std::array<std::uint8_t, 16>& s, size_t round) const noexcept
    {
        for (size_t c = 0; c < 4; ++c)
        {
            const std::uint32_t w = m_rk[round * 4 + c];
            s[4 * c + 0] ^= static_cast<std::uint8_t>((w >> 24) & 0xFF);
            s[4 * c + 1] ^= static_cast<std::uint8_t>((w >> 16) & 0xFF);
            s[4 * c + 2] ^= static_cast<std::uint8_t>((w >> 8) & 0xFF);
            s[4 * c + 3] ^= static_cast<std::uint8_t>(w & 0xFF);
        }
    }

    std::array<std::uint32_t, 60> m_rk{};
};
#else
// Hardware-accelerated Apple CommonCrypto AES-256 ECB single-block cipher
class Aes256BlockCipher
{
public:
    bool Init(const std::uint8_t key32[32])
    {
        if (m_cryptor)
        {
            ::CCCryptorRelease(m_cryptor);
            m_cryptor = nullptr;
        }
        return ::CCCryptorCreate(kCCEncrypt,
                                 kCCAlgorithmAES,
                                 kCCOptionECBMode,
                                 key32,
                                 kCCKeySizeAES256,
                                 nullptr,
                                 &m_cryptor) == kCCSuccess;
    }

    ~Aes256BlockCipher()
    {
        if (m_cryptor)
        {
            ::CCCryptorRelease(m_cryptor);
            m_cryptor = nullptr;
        }
    }

    bool EncryptBlock(const std::uint8_t in[16], std::uint8_t out[16]) const
    {
        if (!m_cryptor) return false;
        size_t moved = 0;
        return ::CCCryptorUpdate(m_cryptor, in, 16, out, 16, &moved) == kCCSuccess && moved == 16;
    }

private:
    CCCryptorRef m_cryptor = nullptr;
};
#endif

// Constant-time GF(2^128) multiplication per NIST SP 800-38D Algorithm 1
void GcmMulBlock(std::array<std::uint8_t, 16>& y, const std::array<std::uint8_t, 16>& h) noexcept
{
    const std::uint64_t xHi = ReadBe64(y.data());
    const std::uint64_t xLo = ReadBe64(y.data() + 8);
    std::uint64_t       vHi = ReadBe64(h.data());
    std::uint64_t       vLo = ReadBe64(h.data() + 8);
    std::uint64_t       zHi = 0;
    std::uint64_t       zLo = 0;

    for (unsigned i = 0; i < 128; ++i)
    {
        const std::uint64_t bit =
            (i < 64) ? ((xHi >> (63 - i)) & 1ULL) : ((xLo >> (127 - i)) & 1ULL);
        const std::uint64_t mask = 0ULL - bit;
        zHi ^= (vHi & mask);
        zLo ^= (vLo & mask);

        const std::uint64_t lsb = vLo & 1ULL;
        vLo                     = (vLo >> 1) | (vHi << 63);
        vHi                     = (vHi >> 1) ^ ((0ULL - lsb) & 0xE100000000000000ULL);
    }
    WriteBe64(y.data(), zHi);
    WriteBe64(y.data() + 8, zLo);
}

void GcmGhashUpdate(std::array<std::uint8_t, 16>&       y,
                    const std::array<std::uint8_t, 16>& h,
                    const std::uint8_t*                 data,
                    size_t                              len) noexcept
{
    size_t offset = 0;
    while (offset < len)
    {
        const size_t chunk = (std::min<size_t>)(16, len - offset);
        for (size_t i = 0; i < chunk; ++i)
        {
            y[i] ^= data[offset + i];
        }
        GcmMulBlock(y, h);
        offset += chunk;
    }
}

void GcmInc32(std::array<std::uint8_t, 16>& cb) noexcept
{
    const std::uint32_t ctr = ReadBe32(cb.data() + 12) + 1U;
    WriteBe32(cb.data() + 12, ctr);
}

bool GcmGctr(const Aes256BlockCipher&          cipher,
             const std::array<std::uint8_t, 16>& icb,
             const std::uint8_t*               in,
             size_t                            len,
             std::uint8_t*                     out)
{
    if (len == 0) return true;
    std::array<std::uint8_t, 16> cb = icb;
    std::array<std::uint8_t, 16> ks{};
    size_t                       offset = 0;
    while (offset < len)
    {
        if (!cipher.EncryptBlock(cb.data(), ks.data()))
        {
            SecureZeroBytes(ks.data(), ks.size());
            return false;
        }
        const size_t chunk = (std::min<size_t>)(16, len - offset);
        for (size_t i = 0; i < chunk; ++i)
        {
            out[offset + i] = static_cast<std::uint8_t>(in[offset + i] ^ ks[i]);
        }
        GcmInc32(cb);
        offset += chunk;
    }
    SecureZeroBytes(ks.data(), ks.size());
    return true;
}

bool GcmComputeTag(const Aes256BlockCipher&          cipher,
                   const std::array<std::uint8_t, 16>& h,
                   const std::array<std::uint8_t, 16>& j0,
                   const std::uint8_t*               aad,
                   size_t                            aad_len,
                   const std::uint8_t*               ct,
                   size_t                            ct_len,
                   std::array<std::uint8_t, 16>&     out_tag)
{
    std::array<std::uint8_t, 16> y{};
    if (aad && aad_len > 0) GcmGhashUpdate(y, h, aad, aad_len);
    if (ct && ct_len > 0) GcmGhashUpdate(y, h, ct, ct_len);

    std::array<std::uint8_t, 16> lenBlock{};
    WriteBe64(lenBlock.data(), static_cast<std::uint64_t>(aad_len) * 8ULL);
    WriteBe64(lenBlock.data() + 8, static_cast<std::uint64_t>(ct_len) * 8ULL);
    GcmGhashUpdate(y, h, lenBlock.data(), lenBlock.size());

    std::array<std::uint8_t, 16> ej0{};
    if (!cipher.EncryptBlock(j0.data(), ej0.data()))
    {
        SecureZeroBytes(y.data(), y.size());
        return false;
    }
    for (size_t i = 0; i < 16; ++i)
    {
        out_tag[i] = static_cast<std::uint8_t>(y[i] ^ ej0[i]);
    }
    SecureZeroBytes(y.data(), y.size());
    SecureZeroBytes(ej0.data(), ej0.size());
    return true;
}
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
    std::array<std::uint8_t, 32> digest{};
#if defined(__APPLE__)
    CC_SHA256_CTX ctx;
    ::CC_SHA256_Init(&ctx);
    const auto* ptr = reinterpret_cast<const unsigned char*>(data.data());
    size_t      rem = data.size();
    while (rem > 0)
    {
        const size_t chunk = (std::min<size_t>)(rem, static_cast<size_t>(1U << 30));
        ::CC_SHA256_Update(&ctx, ptr, static_cast<CC_LONG>(chunk));
        ptr += chunk;
        rem -= chunk;
    }
    ::CC_SHA256_Final(digest.data(), &ctx);
#else
    PortableSha256 sha;
    if (!data.empty())
    {
        sha.Update(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    }
    digest = sha.Final();
#endif
    static constexpr char kHex[] = "0123456789abcdef";
    std::string           hex;
    hex.reserve(64);
    for (std::uint8_t b : digest)
    {
        hex.push_back(kHex[(b >> 4) & 0x0F]);
        hex.push_back(kHex[b & 0x0F]);
    }
    return hex;
#endif
}

bool CryptoRandomBytes(std::uint8_t* out_buf, size_t len)
{
    if (len == 0) return true;
    if (!out_buf) return false;
#ifdef _WIN32
    return NT_SUCCESS(::BCryptGenRandom(
        nullptr, out_buf, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#elif defined(__APPLE__)
    return ::SecRandomCopyBytes(kSecRandomDefault, len, out_buf) == errSecSuccess;
#else
    const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    size_t got = 0;
    while (got < len)
    {
        const ssize_t n = ::read(fd, out_buf + got, len - got);
        if (n < 0)
        {
            if (errno == EINTR) continue;
            ::close(fd);
            return false;
        }
        if (n == 0)
        {
            ::close(fd);
            return false;
        }
        got += static_cast<size_t>(n);
    }
    ::close(fd);
    return true;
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
#elif defined(__APPLE__)
    out_key_32.assign(32, 0);
    const int rc = ::CCKeyDerivationPBKDF(
        kCCPBKDF2,
        passphrase.data(),
        passphrase.size(),
        salt.data(),
        salt.size(),
        kCCPRFHmacAlgSHA256,
        static_cast<unsigned>(iterations),
        out_key_32.data(),
        out_key_32.size());
    if (rc != kCCSuccess)
    {
        out_key_32.clear();
        return false;
    }
    return true;
#else
    const auto*                  pwdBytes = reinterpret_cast<const std::uint8_t*>(passphrase.data());
    std::array<std::uint8_t, 4>  blockIdx{0, 0, 0, 1};
    auto u = PortableHmacSha256(pwdBytes, passphrase.size(), salt.data(), salt.size(), blockIdx.data(), 4);
    auto t = u;
    for (int iter = 1; iter < iterations; ++iter)
    {
        u = PortableHmacSha256(pwdBytes, passphrase.size(), u.data(), u.size());
        for (size_t i = 0; i < 32; ++i)
        {
            t[i] ^= u[i];
        }
    }
    out_key_32.assign(t.begin(), t.end());
    SecureZeroBytes(u.data(), u.size());
    SecureZeroBytes(t.data(), t.size());
    return true;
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
    Aes256BlockCipher cipher;
    if (!cipher.Init(key_32.data())) return false;

    std::array<std::uint8_t, 16> zeroBlock{};
    std::array<std::uint8_t, 16> h{};
    if (!cipher.EncryptBlock(zeroBlock.data(), h.data())) return false;

    std::array<std::uint8_t, 16> j0{};
    std::memcpy(j0.data(), iv_12.data(), 12);
    j0[15] = 1;

    std::array<std::uint8_t, 16> icb = j0;
    GcmInc32(icb);

    std::vector<std::uint8_t> out(plaintext.size() + 16);
    if (!plaintext.empty())
    {
        if (!GcmGctr(cipher,
                     icb,
                     reinterpret_cast<const std::uint8_t*>(plaintext.data()),
                     plaintext.size(),
                     out.data()))
        {
            SecureZeroBytes(h.data(), h.size());
            return false;
        }
    }

    std::array<std::uint8_t, 16> tag{};
    const bool tagOk = GcmComputeTag(
        cipher,
        h,
        j0,
        aad.empty() ? nullptr : reinterpret_cast<const std::uint8_t*>(aad.data()),
        aad.size(),
        plaintext.empty() ? nullptr : out.data(),
        plaintext.size(),
        tag);
    SecureZeroBytes(h.data(), h.size());
    if (!tagOk) return false;

    std::memcpy(out.data() + plaintext.size(), tag.data(), 16);
    out_cipher_plus_tag_16 = std::move(out);
    return true;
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
    Aes256BlockCipher cipher;
    if (!cipher.Init(key_32.data())) return false;

    std::array<std::uint8_t, 16> zeroBlock{};
    std::array<std::uint8_t, 16> h{};
    if (!cipher.EncryptBlock(zeroBlock.data(), h.data())) return false;

    std::array<std::uint8_t, 16> j0{};
    std::memcpy(j0.data(), iv_12.data(), 12);
    j0[15] = 1;

    const size_t                 cipherLen = cipher_plus_tag_16.size() - 16;
    std::array<std::uint8_t, 16> expectedTag{};
    const bool tagOk = GcmComputeTag(
        cipher,
        h,
        j0,
        aad.empty() ? nullptr : reinterpret_cast<const std::uint8_t*>(aad.data()),
        aad.size(),
        cipherLen == 0 ? nullptr : cipher_plus_tag_16.data(),
        cipherLen,
        expectedTag);
    SecureZeroBytes(h.data(), h.size());
    if (!tagOk) return false;

    // Constant-time authentication tag verification before releasing plaintext
    const std::uint8_t* providedTag = cipher_plus_tag_16.data() + cipherLen;
    std::uint8_t        diff        = 0;
    for (size_t i = 0; i < 16; ++i)
    {
        diff |= static_cast<std::uint8_t>(expectedTag[i] ^ providedTag[i]);
    }
    SecureZeroBytes(expectedTag.data(), expectedTag.size());
    if (diff != 0)
    {
        return false;
    }

    std::string plain(cipherLen, '\0');
    if (cipherLen > 0)
    {
        std::array<std::uint8_t, 16> icb = j0;
        GcmInc32(icb);
        if (!GcmGctr(cipher,
                     icb,
                     cipher_plus_tag_16.data(),
                     cipherLen,
                     reinterpret_cast<std::uint8_t*>(plain.data())))
        {
            return false;
        }
    }
    out_plaintext = std::move(plain);
    return true;
#endif
}

}  // namespace lixteen::cloud
