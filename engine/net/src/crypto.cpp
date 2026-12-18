#include <te/net/crypto.h>

#include <te/core/assert.h>

#include <monocypher.h>

#include <cstring>

namespace te::net {

static_assert(sizeof(crypto_blake2b_ctx) <= 256, "Blake2b::m_ctx qua nho");

void blake2b(Span<const u8> data, u8* out, usize outLen) {
    TE_ASSERT(outLen >= 1 && outLen <= 64);
    crypto_blake2b(out, outLen, data.data(), data.size());
}

Blake2b::Blake2b(usize outLen) { reset(outLen); }

void Blake2b::reset(usize outLen) {
    TE_ASSERT(outLen >= 1 && outLen <= 64);
    m_outLen = outLen;
    crypto_blake2b_init(reinterpret_cast<crypto_blake2b_ctx*>(m_ctx), outLen);
}

void Blake2b::update(const void* data, usize size) {
    crypto_blake2b_update(reinterpret_cast<crypto_blake2b_ctx*>(m_ctx), static_cast<const u8*>(data), size);
}

void Blake2b::finish(u8* out) { crypto_blake2b_final(reinterpret_cast<crypto_blake2b_ctx*>(m_ctx), out); }

void toHex(Span<const u8> bytes, char* out) {
    static const char kDigits[] = "0123456789abcdef";
    for (usize i = 0; i < bytes.size(); ++i) {
        out[i * 2] = kDigits[bytes[i] >> 4];
        out[i * 2 + 1] = kDigits[bytes[i] & 15];
    }
    out[bytes.size() * 2] = '\0';
}

bool fromHex(const char* hex, u8* out, usize n) {
    if (!hex) return false;
    for (usize i = 0; i < n; ++i) {
        u8 v = 0;
        for (int k = 0; k < 2; ++k) {
            const char c = hex[i * 2 + static_cast<usize>(k)];
            u8 d;
            if (c >= '0' && c <= '9') d = static_cast<u8>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<u8>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<u8>(c - 'A' + 10);
            else return false;
            v = static_cast<u8>((v << 4) | d);
        }
        out[i] = v;
    }
    return true;
}

} // namespace te::net
